#!/usr/bin/env python3
"""Test the FreeBSD release's packaging (packaging/ in xenogears-pc) on any system, without a disc or FreeBSD.

    python tools/test_freebsd_release.py

1. freebsd_release.py and build-freebsd-release.sh pass the publisher's date, time and private-text scan.
2. Asset names for both tag schemes; refusals of what is no release tag.
3. A region's stage as package paths: the executable and its two schemas in libexec/xenogears-pc/<region>/,
   release.txt (version and kind freebsd) where both executables read it, the desktop entry starting the
   launcher; refused: a Linux ELF, release.txt of another version or kind, no release.txt.
4. The two regions merged: shared files once, a shared file that differs refused, the launcher added; the
   launcher starts the US build, or with --jp or --us that region's, passing the other arguments on.
5. build-freebsd-release.sh with cmake, uname and Python replaced by stand-ins that write down their calls:
   per region one Release build of both engines with the release's version and kind, installed stripped
   into a stage of its own; then the packager with both stages and builds. Refused off FreeBSD.
"""
from __future__ import annotations

import importlib.util
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PACKAGING = ROOT / "tools/publish/repo-port/packaging"
sys.path.insert(0, str(PACKAGING))

failures: list[str] = []


def check(ok: bool, what: str) -> None:
    print(("ok   " if ok else "FAIL ") + what)
    if not ok:
        failures.append(what)


def load(path: Path, name: str):
    spec = importlib.util.spec_from_file_location(name, path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


fr = load(PACKAGING / "freebsd_release.py", "freebsd_release_under_test")
lr = fr.linux_release


def refused(call, *args) -> str:
    try:
        call(*args)
    except fr.ReleaseError as error:
        return str(error)
    return ""


def elf(osabi: int) -> bytes:
    return b"\x7fELF\x02\x01\x01" + bytes([osabi]) + b"\0" * 56 + b"fixture executable, not a build"


def stage(version: str, osabi: int = fr.ELFOSABI_FREEBSD, release: bytes | None = None, region: str = "us") -> list:
    desktop = (ROOT / "port/cmake/xenogears.desktop").read_bytes()
    files = {lr.EXECUTABLE: (elf(osabi) + region.encode(), lr.EXE_MODE),
             lr.SCHEMAS[0]: (b"XGSCHEMA original " + region.encode(), lr.FILE_MODE),
             lr.SCHEMAS[1]: (b"XGSCHEMA enhanced " + region.encode(), lr.FILE_MODE),
             lr.DESKTOP: (desktop, lr.FILE_MODE), lr.ICON: (b"<svg/>", lr.FILE_MODE),
             f"{lr.DOC}/COPYING": (b"GPL", lr.FILE_MODE)}
    if release is not False:
        files[lr.RELEASE] = (release if release is not None else fr.release_text(version), lr.FILE_MODE)
    return [{"rel": rel, "data": data, "mode": mode} for rel, (data, mode) in sorted(files.items())]


def test_scan() -> None:
    publish = load(ROOT / "tools/publish_decomp.py", "publish_decomp_under_test")
    for name in ("freebsd_release.py", "build-freebsd-release.sh"):
        flagged = [line for line in (PACKAGING / name).read_text().splitlines()
                   if publish.LEFTOVER_DATE.search(line) or publish.TIME_OF_DAY.search(line)
                   or publish.FORBIDDEN.search(line)]
        check(not flagged, f"{name} passes the publisher's date/time/private scan ({flagged or 'clean'})")


def test_names() -> None:
    # Tags of the YYYY.MM.N scheme, which every packaging/linux_release.py accepts (its version_of decides).
    n = fr.release_names("v2026.11.26")
    check(n == {"version": "2026.11.26", "pkg": "xenogears-pc-2026.11.26-freebsd15-amd64.pkg",
                "sha256": "xenogears-pc-2026.11.26-freebsd15-amd64.pkg.sha256"}, f"names of a release {n}")
    check(fr.release_names("v2026.11.40")["pkg"] == "xenogears-pc-2026.11.40-freebsd15-amd64.pkg",
          "names of the last YYYY.MM.N release")
    for bad in ("2026.11.26", "v2026.1.0", "v2026.11.26;id", "v2026.11.26/../x", ""):
        check(bool(refused(fr.release_names, bad)), f"tag {bad!r} refused")


def test_region_files() -> None:
    version = "2026.12.01.0"
    files = fr.region_files(stage(version), "jp", version)
    want = {"libexec/xenogears-pc/jp/xenogears", "libexec/xenogears-pc/jp/xenogears.xgschema",
            "libexec/xenogears-pc/jp/xenogears-enhanced.xgschema",
            "libexec/xenogears-pc/share/xenogears-pc/release.txt", lr.DESKTOP, lr.ICON, f"{lr.DOC}/COPYING"}
    check(set(files) == want, f"a region's package paths ({sorted(set(files) ^ want) or 'as expected'})")
    check(files["libexec/xenogears-pc/jp/xenogears"]["mode"] == 0o755, "the executable stays executable")
    check(files["libexec/xenogears-pc/share/xenogears-pc/release.txt"]["data"] == b"version=2026.12.01.0\nkind=freebsd\n",
          "release.txt names the version and kind freebsd")
    entry = files[lr.DESKTOP]["data"].decode()
    check("\nExec=xenogears-pc\n" in entry and "Exec=xenogears\n" not in entry, "the desktop entry starts the launcher")
    check("not a FreeBSD ELF" in refused(fr.region_files, stage(version, osabi=0), "us", version),
          "a Linux (System V) ELF refused")
    check("kind=freebsd" in refused(fr.region_files, stage(version, release=b"version=2026.12.01.0\nkind=deb\n"),
                                    "us", version), "release.txt of kind deb refused")
    check(bool(refused(fr.region_files, stage(version, release=fr.release_text("2026.11.40")), "us", version)),
          "release.txt of another version refused")
    check("no " in refused(fr.region_files, stage(version, release=False), "us", version), "no release.txt refused")


def test_merge_and_launcher() -> None:
    version = "2026.11.40"
    us = fr.region_files(stage(version, region="us"), "us", version)
    jp = fr.region_files(stage(version, region="jp"), "jp", version)
    merged = fr.merge({"us": us, "jp": jp})
    check(len(merged) == 6 + 4 + 1, f"US and JP files, shared once, and the launcher ({len(merged)})")
    check(merged["bin/xenogears-pc"]["mode"] == 0o755, "the launcher is executable")
    check(list(merged) == sorted(merged), "the package's files in order")
    other = dict(jp)
    other[lr.ICON] = {"data": b"<svg>other</svg>", "mode": lr.FILE_MODE}
    check("differs" in refused(fr.merge, {"us": us, "jp": other}), "a shared file that differs refused")
    with tempfile.TemporaryDirectory() as t:
        script = Path(t) / "xenogears-pc"
        script.write_text(fr.LAUNCHER_TEXT.replace("exec ", "printf '%s|' "))
        for args, want in (([], "/usr/local/libexec/xenogears-pc/us/xenogears|"),
                           (["--jp", "a b", "c"], "/usr/local/libexec/xenogears-pc/jp/xenogears|a b|c|"),
                           (["--us", "--jp"], "/usr/local/libexec/xenogears-pc/us/xenogears|--jp|"),
                           (["x", "--jp"], "/usr/local/libexec/xenogears-pc/us/xenogears|x|--jp|")):
            said = subprocess.run(["sh", str(script), *args], capture_output=True, text=True).stdout
            check(said == want, f"launcher {args}: {said!r}")


def test_manifest() -> None:
    m = fr.manifest("2026.12.01.0", {"sdl3": {"origin": "devel/sdl3", "version": "3.4.16"}})
    check(m["name"] == "xenogears-pc" and m["version"] == "2026.12.01.0" and m["abi"] == "FreeBSD:15:amd64"
          and m["prefix"] == "/usr/local" and m["deps"]["sdl3"]["origin"] == "devel/sdl3", "the package manifest")
    check("vulkan-loader" in fr.RUN_TIME, "vulkan-loader is a dependency (SDL opens it at run time)")


def test_build_script() -> None:
    with tempfile.TemporaryDirectory() as t:
        root = Path(t)
        tree, bin_dir, calls = root / "tree", root / "bin", root / "calls"
        (tree / "packaging").mkdir(parents=True)
        (tree / "build/pc").mkdir(parents=True)
        (tree / "build/pc/sources.cmake").write_text("")
        script = tree / "packaging/build-freebsd-release.sh"
        script.write_text((PACKAGING / "build-freebsd-release.sh").read_text())

        def tool(path: Path, body: str = "") -> None:
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(f'#!/bin/sh\necho "{path.name} jobs=${{CMAKE_BUILD_PARALLEL_LEVEL-}} $*" >> "{calls}"\n'
                            + body)
            path.chmod(0o755)

        tool(bin_dir / "cmake")
        tool(bin_dir / "llvm-dwarfdump")
        tool(bin_dir / "gcc14")
        tool(tree / ".venv/bin/python")
        env = {"PATH": f"{bin_dir}:/usr/bin:/bin", "HOME": t}
        tool(bin_dir / "uname", 'case "$1" in -s) echo FreeBSD ;; -m) echo amd64 ;; esac\n')
        done = subprocess.run(["sh", str(script), "--version", "2026.12.01.0", "--out", str(root / "out"),
                               "--jobs", "3"], env=env, capture_output=True, text=True, timeout=60)
        check(done.returncode == 0, f"the build script runs with stand-ins ({done.stderr.strip()[-300:]})")
        lines = calls.read_text().splitlines()
        configured = [line for line in lines if line.startswith("cmake ") and " -S port " in line]
        build = tree / "build/freebsd-release"
        for region, line in zip(("us", "jp"), configured, strict=True):
            for option in (f" -B {build}/{region} ", f" -DXG_VERSION={region.upper()} ", " -DXG_ENGINE=both ",
                           " -DXG_PACKAGE_VERSION=2026.12.01.0 ", " -DXG_INSTALL_KIND=freebsd ",
                           " -DCMAKE_BUILD_TYPE=Release ", f" -DXG_SCHEMA_GCC={bin_dir}/gcc14 "):
                check(option in line + " ", f"{region} configured with{option}")
        check([line for line in lines if " --build " in line] ==
              [f"cmake jobs=3 --build {build}/{r} --parallel 3 --target xenogears" for r in ("us", "jp")],
              "each region builds the one executable, the inner build's jobs from the environment")
        check([line for line in lines if " --install " in line] ==
              [f"cmake jobs=3 --install {build}/{r} --strip --prefix {build}/stage-{r}" for r in ("us", "jp")],
              "each region installed stripped into a stage of its own")
        packaged = [line for line in lines if line.startswith("python ") and " package " in line]
        check(packaged == [f"python jobs=3 -I packaging/freebsd_release.py package --tag v2026.12.01.0 "
                           f"--us-stage {build}/stage-us --us-build {build}/us --jp-stage {build}/stage-jp "
                           f"--jp-build {build}/jp --out-dir {root / 'out'}"], f"then packaged ({packaged})")
        tool(bin_dir / "uname", 'case "$1" in -s) echo Linux ;; -m) echo x86_64 ;; esac\n')
        done = subprocess.run(["sh", str(script), "--version", "2026.12.01.0", "--out", str(root / "out")],
                              env=env, capture_output=True, text=True, timeout=60)
        check(done.returncode == 1 and "FreeBSD amd64" in done.stderr, "refused off FreeBSD")
        done = subprocess.run(["sh", str(script), "--out", str(root / "out")], env=env, capture_output=True,
                              text=True, timeout=60)
        check(done.returncode == 2, "no --version: usage")


def main() -> int:
    test_scan()
    test_names()
    test_region_files()
    test_merge_and_launcher()
    test_manifest()
    test_build_script()
    print(f"test_freebsd_release: {len(failures)} failure(s)" if failures else "test_freebsd_release: ok")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
