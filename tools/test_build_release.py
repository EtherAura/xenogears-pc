#!/usr/bin/env python3
"""Regression checks for the combined release command's offline and output boundaries."""

import argparse
import contextlib
import errno
import hashlib
import io
import json
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
packaging = root / "packaging"
if not (packaging / "build_release.py").is_file():
    packaging = root / "tools" / "publish" / "repo-port" / "packaging"
sys.path.insert(0, str(packaging))
import build_release as release


class ReleaseTests(unittest.TestCase):
    def test_help_describes_disc_inputs_and_desktop_platforms(self):
        with patch.object(sys, "argv", ["build-release.sh", "--help"]), \
             contextlib.redirect_stdout(io.StringIO()) as stdout, self.assertRaises(SystemExit) as exit_status:
            release.main()
        self.assertEqual(exit_status.exception.code, 0)

        # Argparse can wrap within a hyphenated option name in the description.
        unwrapped = re.sub(r"(?<=-)\n[ \t]+", "", stdout.getvalue())
        help_text = " ".join(unwrapped.split())
        discs = help_text.split("--discs DISCS ", 1)[1].split(" --write-tables DIR ", 1)[0]
        tables = help_text.split("--write-tables DIR ", 1)[1].split(" --write-linux DIR ", 1)[0]
        linux = help_text.split("--write-linux DIR ", 1)[1].split(" --tables FILE ", 1)[0]
        self.assertIn("Without --discs, build Linux and Windows executables from link tables", discs)
        self.assertIn("JP Disc 1 image with --region jp for --write-tables or --write-linux", discs)
        self.assertIn("both Disc 1 images with --both-releases", discs)
        self.assertIn("--both-releases with --discs: executables that play the US and the Japanese discs "
                      "(needs both Disc 1 images)", help_text)
        self.assertIn("Linux and Windows link tables", tables)
        self.assertIn("With --both-releases, write both us/ and jp/", tables)
        self.assertIn("With --both-releases, the one tarball holds both releases", linux)
        self.assertIn("--region {us,jp} build one release. Without --discs the default is both releases "
                      "when both layouts are present, otherwise us.", help_text)
        self.assertNotIn("packages only", help_text)

    def test_fetch_bootstraps_pip_before_installing_requirements_pins(self):
        wheel_bytes = b"synthetic pip wheel"
        cases = (
            ("verified", wheel_bytes, "26.2.2", ["download", "wheel install", "version", "pins"], None),
            ("wrong digest", b"wrong bytes", "26.2.2", ["download"], "failed SHA-256 verification"),
            ("old pip", wheel_bytes, "26.2.1", ["download", "wheel install", "version"], "valid pip >= 26.2.2"),
            ("invalid version", wheel_bytes, "invalid", ["download", "wheel install", "version"], "valid pip >= 26.2.2"),
            ("failed install", wheel_bytes, "26.2.2", ["download", "wheel install"], None),
        )
        for case, download_bytes, version, expected, error in cases:
            with self.subTest(case=case), tempfile.TemporaryDirectory() as temp, patch.object(release, "ROOT", root), \
                 patch.object(release, "PIP_WHEEL_SHA256", hashlib.sha256(wheel_bytes).hexdigest()):
                cache = Path(temp).resolve()
                pins = release.python_pins()
                python, ubuntu, mingw = release.cached_tools(cache, pins)
                legacy_key = hashlib.sha256("\0".join([sys.version, *pins]).encode()).hexdigest()[:16]
                legacy_python = cache / f"python-{legacy_key}" / "bin/python3"
                legacy_python.parent.mkdir(parents=True)
                legacy_python.write_bytes(b"legacy Python")
                self.assertNotEqual(python / "bin/python3", legacy_python)
                for marker in (ubuntu / release.UBUNTU_MARK, mingw / release.MINGW_MARK,
                               release.steamdeck_builder(cache) / release.STEAMDECK_MARK):
                    marker.parent.mkdir(parents=True)
                    marker.touch()
                events = []
                staged_python = None

                def download(url, *, timeout):
                    self.assertEqual(url, release.PIP_WHEEL_URL)
                    self.assertTrue(url.startswith("https://"))
                    events.append("download")
                    return io.BytesIO(download_bytes)

                def run(*argv, **kwargs):
                    nonlocal staged_python
                    if argv == (sys.executable, "-I", "-B", release.ROOT / "tools/deps.py", "fetch", "--cache", cache):
                        return
                    if argv[:4] == (sys.executable, "-I", "-m", "venv"):
                        staged_python = argv[4] / "bin/python3"
                        staged_python.parent.mkdir(parents=True)
                        staged_python.touch()
                        return
                    self.assertFalse(python.exists())
                    self.assertEqual(argv[:5], (staged_python, "-I", "-m", "pip", "--isolated"))
                    if argv[5:] == ("--version",):
                        events.append("version")
                        self.assertEqual(kwargs, {"capture_output": True, "text": True})
                        return subprocess.CompletedProcess(argv, 0, f"pip {version} from fixture (python 3.13)\n")
                    if argv[5:] == ("install", "--disable-pip-version-check", "--no-cache-dir", *pins):
                        events.append("pins")
                        return
                    events.append("wheel install")
                    wheel = staged_python.parents[2] / release.PIP_WHEEL_URL.rsplit("/", 1)[1]
                    self.assertEqual(argv[5:], ("install", "--disable-pip-version-check", "--no-index", "--no-deps",
                                               "--force-reinstall", wheel))
                    self.assertEqual(wheel.read_bytes(), wheel_bytes)
                    self.assertEqual(kwargs["env"]["PIP_CONFIG_FILE"], release.os.devnull)
                    if case == "failed install":
                        raise subprocess.CalledProcessError(1, argv)

                with patch.object(release.urllib.request.OpenerDirector, "open", side_effect=download) as opener, \
                     patch.object(release, "run", side_effect=run) as runner:
                    if error:
                        with self.assertRaisesRegex(release.ReleaseError, error):
                            release.fetch(cache, pins, python, ubuntu, mingw)
                    elif case == "failed install":
                        with self.assertRaises(subprocess.CalledProcessError):
                            release.fetch(cache, pins, python, ubuntu, mingw)
                    else:
                        offline = ["build-release.sh", "--discs", str(cache.parent / "discs"), "--cache", str(cache),
                                   "--version", "2026.11.0", "--out", str(cache.parent / "release")]
                        with patch.object(sys, "argv", offline), contextlib.redirect_stderr(io.StringIO()) as stderr, \
                             patch.object(release.release_inputs, "disc_image"):
                            self.assertEqual(release.main(), 1)
                        self.assertIn(f"Run bash build-release.sh --fetch-only --cache {cache}", stderr.getvalue())
                        runner.assert_not_called()
                        opener.assert_not_called()
                        self.assertFalse(python.exists())

                        with patch.object(sys, "argv", ["build-release.sh", "--fetch-only", "--cache", str(cache)]):
                            self.assertEqual(release.main(), 0)
                            self.assertTrue((python / "bin/python3").is_file())
                            runner.reset_mock()
                            opener.reset_mock()
                            self.assertEqual(release.main(), 0)
                        runner.assert_called_once_with(sys.executable, "-I", "-B", root / "tools/deps.py", "fetch",
                                                       "--cache", cache)
                        opener.assert_not_called()
                self.assertEqual(events, expected)
                self.assertEqual(legacy_python.read_bytes(), b"legacy Python")
                self.assertEqual((python / "bin/python3").is_file(), case == "verified")
                if case != "verified":
                    self.assertFalse(python.exists())
                self.assertEqual(list(cache.glob(".python-*")), [])

    @contextlib.contextmanager
    def builder_export(self, *, fail_export=False, marked=True, competing=None):
        with tempfile.TemporaryDirectory() as temp:
            cache = Path(temp)
            dest = cache / "ubuntu-test"

            def run(*argv, **kwargs):
                if argv[:2] == ("docker", "build"):
                    return
                if argv[:2] == ("docker", "create"):
                    return subprocess.CompletedProcess(argv, 0, "created-container\n")
                if argv[:3] == ("docker", "export", "--output"):
                    self.assertEqual(argv[4:], ("created-container",))
                    if fail_export:
                        raise subprocess.CalledProcessError(1, argv)
                    argv[3].write_bytes(b"export")
                    return
                if argv == ("docker", "rm", "created-container"):
                    return
                if argv[:2] == ("tar", "--extract"):
                    self.assertEqual(argv[argv.index("--file") + 1].read_bytes(), b"export")
                    rootfs = argv[argv.index("--directory") + 1]
                    (rootfs / "tool").write_bytes(b"ours")
                    if marked:
                        (rootfs / "builder-ready").write_bytes(b"our marker")
                    if competing is not None:
                        # Another writer finishes after the cache check, before the real rename.
                        dest.mkdir()
                        for name, data in competing.items():
                            (dest / name).write_bytes(data)
                    return
                self.fail(f"unexpected command: {argv}")

            with patch.object(release, "run", side_effect=run) as runner:
                yield cache, dest
            expected = [("docker", "build"), ("docker", "create"), ("docker", "export"), ("docker", "rm")]
            if not fail_export:
                expected.append(("tar", "--extract"))
            self.assertEqual([call.args[:2] for call in runner.call_args_list], expected)

    def test_fetch_image_export_failure_removes_container(self):
        with self.builder_export(fail_export=True) as (cache, dest):
            with self.assertRaises(subprocess.CalledProcessError) as caught:
                release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
            self.assertEqual(caught.exception.cmd[:2], ("docker", "export"))
            self.assertEqual(list(cache.iterdir()), [])

    def test_fetch_image_rejects_missing_marker_before_install(self):
        with self.builder_export(marked=False) as (cache, dest):
            with self.assertRaisesRegex(release.ReleaseError, "builder-ready"):
                release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
            self.assertEqual(list(cache.iterdir()), [])

    def test_fetch_image_installs_and_reuses_rootfs(self):
        with self.builder_export() as (cache, dest):
            release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
            self.assertEqual(list(cache.iterdir()), [dest])
            self.assertEqual(self.table_tree(dest), {"tool": b"ours", "builder-ready": b"our marker"})

            (dest / "keep").write_bytes(b"existing")
            before = self.table_tree(cache)
            with patch.object(release, "run") as runner:
                release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
            runner.assert_not_called()
            self.assertEqual(self.table_tree(cache), before)

    def test_fetch_image_competing_install_requires_marker(self):
        for marked in (True, False):
            competing = {"other": b"competing tool"}
            if marked:
                competing["builder-ready"] = b"competing marker"
            with self.subTest(marked=marked), self.builder_export(competing=competing) as (cache, dest):
                if marked:
                    release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
                else:
                    with self.assertRaises(OSError) as caught:
                        release.fetch_image(cache, release.BUILDER_RECIPE, dest, "builder-ready")
                    self.assertIn(caught.exception.errno, (errno.EEXIST, errno.ENOTEMPTY))
                self.assertEqual(list(cache.iterdir()), [dest])
                self.assertEqual(self.table_tree(dest), competing)

    def test_pip_bootstrap_identity_changes_only_the_python_cache_key(self):
        cache = Path("cache")
        pins = ["tool==1.0"]
        python, ubuntu, mingw = release.cached_tools(cache, pins)
        for field, value in (("PIP_WHEEL_URL", release.PIP_WHEEL_URL + ".new"),
                             ("PIP_WHEEL_SHA256", "0" * 64), ("PIP_FLOOR", (26, 2, 3))):
            with self.subTest(field=field), patch.object(release, field, value):
                updated_python, updated_ubuntu, updated_mingw = release.cached_tools(cache, pins)
                self.assertNotEqual(updated_python, python)
                self.assertEqual((updated_ubuntu, updated_mingw), (ubuntu, mingw))

    ANDROID_PIP_NAMES = ("pip_floor", "pip_wheel_url", "pip_wheel_sha")

    @classmethod
    def android_pip_bootstrap(cls, script):
        """Read the Android script's pip declarations as data: each a single plain top-level assignment."""
        found = {}
        for line in script.splitlines():
            name, sep, value = line.partition("=")
            if sep and name in cls.ANDROID_PIP_NAMES:
                if name in found:
                    raise ValueError(f"{name} is assigned more than once")
                if not value or any(c in value for c in "\"'$`;# \t\\"):
                    raise ValueError(f"{name} has no plain literal value: {value!r}")
                found[name] = value
        missing = [name for name in cls.ANDROID_PIP_NAMES if name not in found]
        if missing:
            raise ValueError(f"missing declarations: {', '.join(missing)}")
        return found

    @staticmethod
    def pip_bootstrap_drift(android):
        """Fields where the Android bootstrap differs from the desktop constants (empty when in step)."""
        drift = []
        if android["pip_floor"] != ".".join(map(str, release.PIP_FLOOR)):
            drift.append("floor")
        if android["pip_wheel_url"] != release.PIP_WHEEL_URL:
            drift.append("url")
        if android["pip_wheel_sha"] != release.PIP_WHEEL_SHA256:
            drift.append("sha256")
        return drift

    def test_android_and_desktop_share_the_pip_bootstrap(self):
        script = (packaging / "build-android-release.sh").read_text()
        android = self.android_pip_bootstrap(script)
        self.assertEqual(self.pip_bootstrap_drift(android), [])

        # The issue's floor is a lower bound; a later pinned release may raise it.
        self.assertGreaterEqual(release.PIP_FLOOR, (26, 2, 2))
        self.assertEqual(len(release.PIP_FLOOR), 3)
        self.assertRegex(release.PIP_WHEEL_SHA256, r"\A[0-9a-f]{64}\Z")
        self.assertRegex(release.PIP_WHEEL_URL, r"\Ahttps://files\.pythonhosted\.org/packages/\S+\.whl\Z")
        wheel_version = release.PIP_WHEEL_URL.rsplit("/", 1)[1].split("-")[1]
        self.assertGreaterEqual(tuple(map(int, wheel_version.split("."))), release.PIP_FLOOR,
                                "the pinned wheel must itself satisfy the floor")

        # Harmless in-memory drift of one field at a time is caught; the real script is untouched.
        drifted = {"pip_floor": ("floor", "26.2.1"), "pip_wheel_url": ("url", android["pip_wheel_url"] + ".old"),
                   "pip_wheel_sha": ("sha256", "0" * 64)}
        for name, (field, value) in drifted.items():
            with self.subTest(drift=name):
                line = f"{name}={android[name]}"
                self.assertEqual(script.count(line), 1)
                self.assertEqual(self.pip_bootstrap_drift(
                    self.android_pip_bootstrap(script.replace(line, f"{name}={value}"))), [field])
        for name in self.ANDROID_PIP_NAMES:
            line = f"{name}={android[name]}"
            for case, text in (("missing", script.replace(line, "")),
                               ("commented", script.replace(line, f"# {line}")),
                               ("empty", script.replace(line, f"{name}=")),
                               ("indirect", script.replace(line, f"{name}=$other")),
                               ("duplicate", script.replace(line, f"{line}\n{name}=other"))):
                with self.subTest(name=name, case=case), self.assertRaises(ValueError):
                    self.android_pip_bootstrap(text)

    def test_integrator_version_and_offline_dispatch(self):
        argv = ["build-release.sh", "--discs", "player discs", "--cache", "cache",
                "--version", "2026.11.0", "--out", "out"]
        with patch.object(sys, "argv", argv), patch.object(release, "python_pins", return_value=[]), \
             patch.object(release, "fetch") as fetch, patch.object(release, "build") as build:
            self.assertEqual(release.main(), 0)
        fetch.assert_not_called()
        self.assertEqual(build.call_args.args[-1], "v2026.11.0")

    def test_fetch_provisions_cache_only(self):
        argv = ["build-release.sh", "--fetch-only", "--cache", "cache"]
        with patch.object(sys, "argv", argv), patch.object(release, "python_pins", return_value=[]), \
             patch.object(release, "fetch") as fetch, patch.object(release, "build") as build:
            self.assertEqual(release.main(), 0)
        fetch.assert_called_once()
        build.assert_not_called()

    def test_linux_failure_leaves_windows_outputs_private(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out, python, ubuntu, mingw = (root / name for name in ("out", "python", "ubuntu", "mingw"))
            out.mkdir()
            (out / "keep").write_text("existing")
            self.tools(python, ubuntu, mingw)

            def windows(work, tree, cache, py, builder, mingw, discs, tag, pending, compiler, tables, both_releases):
                self.assertFalse(both_releases)
                (pending / "windows.zip").write_bytes(b"private")

            args = argparse.Namespace(discs=root / "discs", out=out, scratch=root, makensis=None, both_releases=False)
            with patch.object(release.release_inputs, "disc_image", return_value=root / "disc.bin"), \
                 patch.object(release.release_inputs, "copy_tree"), patch.object(release.shutil, "which", return_value="tool"), \
                 patch.object(release, "run"), patch.object(release, "build_windows", side_effect=windows), \
                 patch.object(release, "build_linux", side_effect=subprocess.CalledProcessError(1, "linux")):
                with self.assertRaises(subprocess.CalledProcessError):
                    release.build(args, root / "cache", python, ubuntu, mingw, "v2026.11.0")
            self.assertEqual([p.name for p in out.iterdir()], ["keep"])
            self.assertFalse(list(root.glob(".xenogears-release-*")))

    @staticmethod
    def tools(python: Path, ubuntu: Path, mingw: Path) -> None:
        """A complete cache: the three given, and the Steam Deck builder in the folder cache beside them."""
        steamdeck = release.steamdeck_builder(python.parent / "cache")
        for tool in (python / "bin/python3", ubuntu / release.UBUNTU_MARK, mingw / release.MINGW_MARK,
                     steamdeck / release.STEAMDECK_MARK):
            tool.parent.mkdir(parents=True)
            tool.touch()

    @staticmethod
    def installed(stage: Path, platform: str = "linux", exe: str = "one executable", extra: tuple = ()) -> Path:
        """What the build of both engines installs into a stage: the one executable and each engine's state schema
        (extra: more files, as a build of the Enhanced engine alone would leave)."""
        name = release.EXECUTABLE[platform]
        for rel in (name, *release.SCHEMAS[platform], *extra):
            (stage / rel).parent.mkdir(parents=True, exist_ok=True)
            (stage / rel).write_text(exe if rel == name else rel)
        return stage

    @staticmethod
    def tables_of(folder: Path, region: str, platform: str, engine: str) -> Path:
        """A build's own link tables, as port/CMakeLists.txt XG_WRITE_LINK_TABLES names them (config.txt)."""
        (folder / "link-tables").mkdir(parents=True, exist_ok=True)
        (folder / "link-tables/config.txt").write_text(
            f"{region} {release.TABLES_CONFIG[platform].format(engine=engine)}\n")
        return folder

    def both_build(self, build: Path, region: str, platform: str) -> Path:
        """A build of both engines with its tables written: the Original's in it, the Enhanced's in enhanced/."""
        for engine, folder in release.engine_folders(build).items():
            self.tables_of(folder, region, platform, engine)
        return build

    def test_one_executable_per_platform_and_tables_per_engine(self):
        """The names every part of a release agrees on: one executable with both engines per platform, a state
        schema per engine beside it, one build folder, the Enhanced engine's build inside it."""
        self.assertEqual(release.EXECUTABLE, {"linux": "bin/xenogears", "windows": "xenogears.exe"})
        self.assertEqual(release.SCHEMAS["linux"], ("share/xenogears-pc/xenogears.xgschema",
                                                    "share/xenogears-pc/xenogears-enhanced.xgschema"))
        self.assertEqual(release.SCHEMAS["windows"], ("xenogears.xgschema", "xenogears-enhanced.xgschema"))
        self.assertEqual(release.JP_SCHEMAS["windows"], self.JP_SCHEMAS)
        self.assertEqual(release.JP_SCHEMAS["linux"], tuple(f"share/xenogears-pc/{name}" for name in self.JP_SCHEMAS))
        self.assertEqual(release.ENGINE_ALONE["linux"], ("bin/xenogears-enhanced",
                                                         "share/applications/xenogears-enhanced.desktop"))
        self.assertEqual(release.ENGINE_ALONE["windows"], ("xenogears-enhanced.exe",))
        self.assertEqual((release.LINUX_BUILD.format(region="jp"), release.WINDOWS_BUILD.format(region="jp")),
                         ("jp-both", "win-jp-dist"))
        self.assertEqual(release.engine_folders(Path("b")), {"original": Path("b"), "enhanced": Path("b/enhanced")})
        self.assertEqual([release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES],
                         ["original-linux-x86_64", "enhanced-linux-x86_64", "original-windows-x86_64",
                          "enhanced-windows-x86_64"])

    def test_a_stage_holds_the_one_executable_and_both_schemas(self):
        """staged_executable(): the executable with each engine's state schema, and nothing of an executable of
        the Enhanced engine alone, not even a link of that name."""
        for platform, who in (("linux", "the builder"), ("windows", "the Windows builder")):
            exe, (original, enhanced) = release.EXECUTABLE[platform], release.SCHEMAS[platform]
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                stage = self.installed(Path(temp) / "stage", platform)
                self.assertEqual(release.staged_executable(stage, platform), stage / exe)
                for alone in release.ENGINE_ALONE[platform]:
                    (stage / alone).parent.mkdir(parents=True, exist_ok=True)
                    for make in (lambda p: p.write_text("enhanced alone"), lambda p: p.symlink_to(Path(exe).name)):
                        make(stage / alone)
                        with self.assertRaisesRegex(release.ReleaseError, f"{who} left {alone}: a release holds one "
                                                                          "executable with both engines"):
                            release.staged_executable(stage, platform)
                        (stage / alone).unlink()
                self.assertEqual(release.staged_executable(stage, platform), stage / exe)
                # Windows takes a name in any case for the same file; elsewhere another case is another name
                other_case = stage / release.ENGINE_ALONE[platform][0].upper()
                other_case.parent.mkdir(parents=True, exist_ok=True)
                other_case.write_text("enhanced alone")
                if platform == "windows":
                    with self.assertRaisesRegex(release.ReleaseError, "left XENOGEARS-ENHANCED.EXE: a release holds one"):
                        release.staged_executable(stage, platform)
                else:
                    self.assertEqual(release.staged_executable(stage, platform), stage / exe)
                other_case.unlink()
                for rel, spoil in ((enhanced, lambda p: p.unlink()), (enhanced, lambda p: p.write_text("")),
                                   (original, lambda p: p.unlink()), (exe, lambda p: p.write_text("")),
                                   (exe, lambda p: p.unlink())):
                    kept = (stage / rel).read_bytes() if (stage / rel).exists() else None
                    spoil(stage / rel)
                    with self.assertRaisesRegex(release.ReleaseError, f"{who} left no {rel}$"):
                        release.staged_executable(stage, platform)
                    if kept:
                        (stage / rel).write_bytes(kept)
                (stage / enhanced).unlink()
                (stage / enhanced).symlink_to(Path(original).name)  # a schema must be a file of its own
                with self.assertRaisesRegex(release.ReleaseError, f"{who} left no {enhanced}$"):
                    release.staged_executable(stage, platform)

    def test_debian_builder_recipes_are_pinned(self):
        """mingw_debian.Dockerfile and steamdeck_debian.Dockerfile: the base by digest, every package but
        ca-certificates from one archive snapshot read after expiry with errors fatal, no file copied in, the
        shared mount point, a final non-root user."""
        for recipe, base, packages in (
                (release.MINGW_RECIPE, "forky",
                 ("gcc-mingw-w64-x86-64-posix", "g++-mingw-w64-x86-64-posix", "binutils-mingw-w64-x86-64",
                  "cmake", "ninja-build", "meson", "nasm", "glslc", "python3-yaml", "libvulkan-dev")),
                # Debian 13 has SteamOS 3.8's glibc; the headers SDL loads a Deck's sound, screen and buttons with
                (release.STEAMDECK_RECIPE, "trixie",
                 ("gcc", "cmake", "ninja-build", "meson", "nasm", "python3", "libpipewire-0.3-dev", "libpulse-dev",
                  "libasound2-dev", "libwayland-dev", "libdecor-0-dev", "libx11-dev", "libudev-dev", "libdbus-1-dev"))):
            with self.subTest(recipe=recipe.name):
                text = recipe.read_text()
                steps = re.sub(r"\\\n\s*", " ",
                               "\n".join(l for l in text.splitlines() if not l.lstrip().startswith("#")))
                froms = re.findall(r"^FROM (.+)$", steps, re.M)
                self.assertEqual(len(froms), 1)
                self.assertRegex(froms[0], rf"^--platform=linux/amd64 debian:{base}@sha256:[0-9a-f]{{64}}$")
                parts = [" ".join(part.split()) for line in re.findall(r"^RUN (.+)$", steps, re.M)
                         for part in line.split(";")]
                snapshot = re.findall(r"--snapshot=(\d{8}T\d{6}Z)", steps)
                self.assertEqual(len(set(snapshot)), 1, snapshot)
                allow_expired = "-o Acquire::Check-Valid-Until=false"
                updates = [part for part in parts if part.startswith("apt-get update")]
                self.assertEqual(updates, ["apt-get update", f"apt-get update --snapshot={snapshot[0]} {allow_expired} "
                                                             "-o APT::Update::Error-Mode=any"])
                installs = [part for part in parts if "apt-get install" in part]
                self.assertEqual(len(installs), 2)
                self.assertEqual(installs[0],
                                 "DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends ca-certificates")
                self.assertIn(f"--snapshot={snapshot[0]} {allow_expired}", installs[1])
                for package in packages:
                    self.assertIn(package, installs[1].split())
                # one thread model: x86_64-w64-mingw32-gcc is posix
                self.assertNotIn("gcc-mingw-w64-x86-64-win32", installs[1])
                self.assertLess(parts.index("rm -rf /var/lib/apt/lists/*"), parts.index(updates[1]))
                self.assertIn("mkdir -p /work", parts)
                self.assertNotRegex(steps, r"^(COPY|ADD|ENV|ARG) ", "nothing is copied in and nothing set for the build")
                self.assertRegex(steps.rstrip().splitlines()[-2], r"^USER [1-9]\d*:[1-9]\d*$")
                self.assertNotRegex(steps, r"\b(curl|wget|pip3?|git)\b|https?://")

    def test_steam_deck_archive_is_made_of_the_finished_linux_tarball(self):
        """build_steamdeck(): the libraries built offline in their own builder from the cache's pinned sources, then
        packaged with the Linux tarball just made; an archive that held another executable would stop the release."""
        tag = "v2026.12.10.0"
        linux = release.linux_release.release_names(tag)["tarball"]
        with tempfile.TemporaryDirectory() as temp:
            work = Path(temp)
            tree, cache, pending = work / "tree", work / "cache", work / "pending"
            pending.mkdir()
            packaged = {}

            def package(tag_, tarball, libs, out):
                self.assertEqual((tag_, tarball, libs, out), (tag, pending / linux, work / "steamdeck/libs", pending))
                self.assertTrue(ran.called)  # built first
                return {"tarball": str(out / "deck.tar.gz"), "program": ["bin/xenogears: starts with GLIBC_2.38"]}

            def digest(path, four_part):
                self.assertFalse(four_part)
                return packaged[path.name]

            for same in (True, False):
                packaged.update({linux: "audited", "deck.tar.gz": "audited" if same else "another"})
                with self.subTest(same=same), patch.object(release, "run") as ran, \
                     patch.object(release.steamdeck_release, "package", side_effect=package), \
                     patch.object(release, "packaged_executable", side_effect=digest), \
                     contextlib.redirect_stdout(io.StringIO()) as said:
                    if same:
                        release.build_steamdeck(work, tree, cache, work / "root", tag, pending)
                        self.assertEqual(said.getvalue(), "Steam Deck: bin/xenogears: starts with GLIBC_2.38\n")
                    else:
                        with self.assertRaisesRegex(release.ReleaseError,
                                                    "deck.tar.gz holds another executable than " + linux):
                            release.build_steamdeck(work, tree, cache, work / "root", tag, pending)
                    argv = [str(part) for part in ran.call_args.args]
                    self.assertEqual(argv[0], "bwrap")
                    self.assertIn("--unshare-net", argv)
                    self.assertIn("--clearenv", argv)
                    binds = {argv[i + 2]: (argv[i], argv[i + 1]) for i, part in enumerate(argv)
                             if part in ("--ro-bind", "--bind")}
                    self.assertEqual(binds, {"/": ("--ro-bind", str(work / "root")),
                                             "/work/source": ("--ro-bind", str(tree)),
                                             "/work/build": ("--bind", str(work / "steamdeck")),
                                             "/work/cache": ("--ro-bind", str(cache))})
                    self.assertEqual(argv[-2:], ["/bin/bash", "/work/source/packaging/build-steamdeck-libs.sh"])
                (work / "steamdeck").rmdir()
        names, _ = release.asset_names(tag)
        for name in ("xenogears-pc-2026.12.10.0-steamdeck-x86_64.tar.gz",
                     "xenogears-pc-2026.12.10.0-steamdeck-x86_64.tar.gz.sha256"):
            self.assertIn(name, names)

    @contextlib.contextmanager
    def pending_bundle(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            pending = root / "pending"
            pending.mkdir()
            names, _ = release.asset_names("v2026.11.0")
            for name in names:
                if not name.endswith(".sha256"):
                    (pending / name).write_text(name)
            for name in names:
                if name.endswith(".sha256"):
                    asset = name.removesuffix(".sha256")
                    (pending / name).write_text(f"{hashlib.sha256(asset.encode()).hexdigest()}  {asset}\n")
            yield root, pending, names

    def test_complete_bundle_requires_every_checksum(self):
        with self.pending_bundle() as (root, pending, names):
            out = root / "subfolder" / "out"
            sidecar = pending / next(name for name in names if name.endswith(".deb.sha256"))
            checksum = sidecar.read_text()
            sidecar.write_text("bad checksum\n")
            with self.assertRaisesRegex(release.ReleaseError, "SHA-256 does not match"):
                release.promote(pending, out, names)
            self.assertFalse(out.parent.exists())
            sidecar.write_text(checksum)
            with contextlib.redirect_stdout(io.StringIO()):
                release.promote(pending, out, names)
            self.assertEqual({p.name for p in out.iterdir()}, set(names))

    def test_promote_rolls_back_partial_second_asset(self):
        for existing_out in (False, True):
            with self.subTest(existing_out=existing_out), self.pending_bundle() as (root, pending, names):
                kept = root / "existing"
                kept.mkdir()
                sentinel = kept / "keep"
                sentinel.write_bytes(b"existing contents")
                out = kept if existing_out else kept / "new" / "nested" / "out"
                first, second = out / names[0], out / names[1]
                failure = OSError(errno.ENOSPC, "disk full during second write")
                open_file = Path.open

                def open_output(path, mode="r", *args, **kwargs):
                    stream = open_file(path, mode, *args, **kwargs)
                    if path == second and mode == "xb":
                        write = stream.write

                        def partial_write(data):
                            self.assertEqual(data, (pending / names[1]).read_bytes())
                            prefix = data[:len(data) // 2]
                            self.assertTrue(prefix)
                            write(prefix)
                            stream.flush()
                            self.assertEqual(first.read_bytes(), (pending / names[0]).read_bytes())
                            self.assertEqual(second.read_bytes(), prefix)
                            raise failure

                        stream.write = partial_write
                    return stream

                with patch.object(Path, "open", open_output), contextlib.redirect_stdout(io.StringIO()) as said, \
                     self.assertRaises(release.ReleaseError) as caught:
                    release.promote(pending, out, names)
                self.assertIs(caught.exception.__cause__, failure)
                self.assertEqual(said.getvalue(), "")
                self.assertFalse(pending.exists())
                self.assertEqual(list(kept.iterdir()), [sentinel])
                self.assertEqual(sentinel.read_bytes(), b"existing contents")
                message = str(caught.exception)
                self.assertIn(f"promoting the release bundle: {failure}", message)
                self.assertIn(f"wrote and then removed {names[0]}, {names[1]}", message)
                if existing_out:
                    self.assertNotIn("made and then removed the folder", message)
                else:
                    folders = f"{out}, {out.parent}, {out.parent.parent}"
                    self.assertIn(f"made and then removed the folder {folders}", message)
                self.assertNotIn("left behind", message)

    def main(self, *argv):
        with patch.object(sys, "argv", ["build-release.sh", *argv]), patch.object(release, "python_pins", return_value=[]), \
             patch.object(release, "fetch") as fetch, patch.object(release, "fetch_free") as builder, \
             patch.object(release, "build") as build, patch.object(release, "build_free") as free, \
             patch.object(release, "build_tables") as self.tables, \
             patch.object(release, "build_linux_tarball") as self.linux, \
             contextlib.redirect_stderr(io.StringIO()) as self.stderr:
            try:
                status = release.main()
            except SystemExit as stop:
                status = stop.code
        return status, fetch, builder, build, free

    def test_invalid_explicit_versions_stop_before_builder_setup(self):
        for version in ("", "v2026.13.1"):
            with self.subTest(version=version), patch.object(release, "cached_tools", wraps=release.cached_tools) as cached:
                status, fetch, fetch_free, build, build_free = self.main("--version", version)
                self.assertNotEqual(status, 0)
                self.assertIn(f"invalid release version {version!r}", self.stderr.getvalue())
                for call in (cached, fetch, fetch_free, build, build_free, self.tables, self.linux):
                    call.assert_not_called()

    def test_unreadable_package_reports_artifact_through_main(self):
        tag = "v2026.11.0"
        tarball = release.linux_release.release_names(tag)["tarball"]
        archive = release.windows_release.release_names(tag)["zip"]
        for artifact in (tarball, archive):
            with self.subTest(artifact=artifact), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                python, ubuntu, mingw = (root / name for name in ("python", "ubuntu", "mingw"))
                self.tools(python, ubuntu, mingw)
                argv = ["build-release.sh", "--discs", str(root / "discs"), "--cache", str(root / "cache"),
                        "--version", tag, "--out", str(root / "out")]

                def windows(work, tree, cache, py, builder, mingw, discs, tag, pending, compiler, tables,
                            both_releases):
                    self.assertFalse(both_releases)
                    (pending / archive).write_bytes(b"not a ZIP")
                    for engine in release.ENGINES:
                        (tables / engine).mkdir()
                        (tables / engine / "installed.sha256").write_text("unused\n")

                def linux(builder, tree, build, *args, out):
                    self.installed(build / "us-stage")
                    self.installed(build / "stage/usr")
                    (out / tarball).write_bytes(b"not a tarball")

                with patch.object(sys, "argv", argv), patch.object(release, "python_pins", return_value=[]), \
                     patch.object(release, "cached_tools", return_value=(python, ubuntu, mingw)), \
                     patch.object(release.release_inputs, "disc_image", return_value=root / "disc.bin"), \
                     patch.object(release.release_inputs, "copy_tree"), \
                     patch.object(release.release_inputs, "tree_digest", return_value="d1"), \
                     patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release.shutil, "which", return_value="tool"), patch.object(release, "run"), \
                     patch.object(release, "build_windows", side_effect=windows), \
                     patch.object(release, "builder", side_effect=linux), \
                     contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as stderr:
                    if artifact == archive:
                        with patch.object(release, "build_linux"), patch.object(release, "build_steamdeck"):
                            status = release.main()
                    else:
                        status = release.main()
                self.assertEqual(status, 1)
                self.assertTrue(stderr.getvalue().startswith(f"build-release: could not read {artifact}"))
                self.assertNotIn("Traceback", stderr.getvalue())

    def test_explicit_versions_dispatch_with_canonical_tag(self):
        tag = "v2026.12.10.0"
        for version in ("2026.12.10.0", tag):
            with self.subTest(version=version):
                status, _, fetch_free, _, build_free = self.main("--version", version)
                self.assertEqual(status, 0)
                fetch_free.assert_called_once()
                build_free.assert_called_once()
                self.assertEqual(build_free.call_args.args[-1], tag)

    def test_without_discs_builds_from_the_tables(self):
        status, fetch, builder, build, free = self.main("--cache", "cache", "--version", "2026.11.0", "--out", "out",
                                                        "--region", "jp", "--reproduce")
        self.assertEqual(status, 0)
        build.assert_not_called()
        fetch.assert_not_called()
        builder.assert_not_called()  # an explicit cache is never fetched into
        args = free.call_args.args[0]
        self.assertEqual((args.region, args.reproduce, free.call_args.args[-1]), ("jp", True, "v2026.11.0"))
        status, fetch, builder, build, free = self.main()
        self.assertEqual(status, 0)
        fetch.assert_not_called()  # no Python tools: the builders, and Windows's library sources
        self.assertEqual(builder.call_args.args[-1], ("linux", "windows"))
        self.assertIsNone(free.call_args.args[0].region)  # build_free chooses the default from the layouts
        status, fetch, builder, build, free = self.main("--only", "linux", "--out", "custom-output")
        self.assertEqual((status, builder.call_args.args[-1], free.call_args.args[0].only), (0, ("linux",), "linux"))
        free.assert_called_once()
        self.assertEqual(free.call_args.args[0].out, Path("custom-output"))

        for cache_args in ((), ("--cache", "cache")):
            with self.subTest(cache_args=cache_args):
                status, fetch, builder, build, free = self.main("--only", "windows", *cache_args)
                self.assertEqual(status, 0)
                free.assert_called_once()
                self.assertEqual(free.call_args.args[0].only, "windows")
                if cache_args:
                    builder.assert_not_called()
                else:
                    builder.assert_called_once()
                    self.assertEqual(builder.call_args.args[-1], ("windows",))
                for call in (fetch, build, self.tables, self.linux):
                    call.assert_not_called()

    def test_without_discs_default_hands_one_cache_to_both_builders(self):
        with tempfile.TemporaryDirectory() as tmp:
            cache = Path(tmp).resolve()
            ubuntu, mingw = release.cached_tools(cache, [])[1:]  # computed here, not read back from the mocks
            with patch.object(release, "DEFAULT_CACHE", Path(tmp)):
                status, fetch, builder, build, free = self.main()
        self.assertEqual(status, 0)
        self.assertEqual(builder.call_args.args, (cache, ubuntu, mingw, ("linux", "windows")))
        self.assertEqual(free.call_args.args[1:4], (cache, ubuntu, mingw))
        self.assertIsNone(free.call_args.args[0].only)

    def test_options_of_the_other_mode_are_refused(self):
        for argv in (["--write-tables", "tables"], ["--makensis", "makensis"], ["--discs", "d", "--region", "us"],
                     ["--discs", "d", "--reproduce"], ["--fetch-only", "--reproduce"],
                     ["--discs", "d", "--tables", "t.tar.gz"], ["--fetch-only", "--tables", "t.tar.gz"],
                     ["--fetch-only", "--write-tables", "tables"], ["--discs", "d", "--only", "linux"],
                     ["--fetch-only", "--only", "windows"], ["--only", "macos"],
                     ["--discs", "d", "--write-tables", "tables", "--out", "out"],
                     ["--discs", "d", "--write-tables", "tables", "--version", "2026.11.0"],
                     ["--discs", "d", "--write-tables", "tables", "--makensis", "makensis"],
                     ["--write-linux", "dir"], ["--fetch-only", "--write-linux", "dir"],
                     ["--discs", "d", "--write-linux", "dir", "--out", "out"],
                     ["--discs", "d", "--write-linux", "dir", "--makensis", "makensis"],
                     ["--discs", "d", "--write-linux", "dir", "--write-tables", "tables"],
                     ["--discs", "d", "--write-linux", "dir", "--only", "linux"]):
            with self.subTest(argv=argv):
                status, fetch, builder, build, free = self.main(*argv)
                self.assertEqual(status, 2)
                for call in (fetch, builder, build, free, self.tables, self.linux):
                    call.assert_not_called()

    def test_both_releases_requires_disc_packages(self):
        for argv, conflict in ((("--fetch-only",), "--fetch-only"), ((), "--discs"),
                               (("--discs", "d", "--region", "us"), "--region"),
                               (("--discs", "d", "--region", "jp"), "--region"),
                               (("--discs", "d", "--write-tables", "t", "--region", "us"), "--region"),
                               (("--discs", "d", "--write-tables", "t", "--region", "jp"), "--region"),
                               (("--discs", "d", "--write-linux", "l", "--region", "us"), "--region"),
                               (("--discs", "d", "--write-linux", "l", "--region", "jp"), "--region")):
            with self.subTest(argv=argv), patch.object(release, "cached_tools") as cached:
                status, fetch, builder, build, free = self.main("--both-releases", *argv)
                self.assertEqual(status, 2)
                message = self.stderr.getvalue().splitlines()[-1]
                self.assertIn("--both-releases", message)
                self.assertIn(conflict, message)
                for call in (cached, fetch, builder, build, free, self.tables, self.linux):
                    call.assert_not_called()

    def test_both_releases_dispatches_to_tables_or_linux_tarball(self):
        for option in ("--write-tables", "--write-linux"):
            with self.subTest(option=option):
                status, fetch, builder, build, free = self.main("--both-releases", "--discs", "d", "--cache", "cache",
                                                                option, "dest")
                self.assertEqual(status, 0)
                chosen, other = (self.tables, self.linux) if option == "--write-tables" else (self.linux, self.tables)
                chosen.assert_called_once()
                args = chosen.call_args.args[0]
                self.assertEqual((args.region, args.both_releases), ("us", True))
                for call in (fetch, builder, build, free, other):
                    call.assert_not_called()

    def test_missing_japanese_disc_stops_before_fetch_or_build(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            discs = root / "player discs"
            discs.mkdir()
            (discs / "us.bin").touch()
            for region in ("us", "jp"):
                config = root / "config" / region
                config.mkdir(parents=True)
                (config / "disc.yaml").write_text(f"image: {region}.bin\n")
            for mode in ((), ("--write-tables", "tables"), ("--write-linux", "local")):
                command = ["build-release.sh", "--discs", str(discs), "--both-releases", *mode]
                with self.subTest(mode=mode), patch.object(sys, "argv", command), patch.object(release, "ROOT", root), \
                     patch.object(release, "DEFAULT_CACHE", root / "cache"), \
                     patch.object(release, "python_pins", return_value=[]), patch.object(release, "fetch") as fetch, \
                     patch.object(release, "run") as run, patch.object(release.release_inputs, "copy_tree") as copy, \
                     patch.object(release, "build_windows") as windows, patch.object(release, "build_linux") as linux, \
                     patch.object(release, "builder") as builder, patch.object(release, "windows_builder") as win, \
                     patch.object(release, "build_steamdeck") as deck, \
                     contextlib.redirect_stderr(io.StringIO()) as said:
                    self.assertEqual(release.main(), 1)
                    self.assertIn("--both-releases needs the Japanese Disc 1 image", said.getvalue())
                    self.assertIn("no jp.bin", said.getvalue())
                    for call in (fetch, run, copy, windows, linux, deck, builder, win):
                        call.assert_not_called()

    def test_both_releases_refuses_write_destinations_overlapping_discs_or_cache(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            discs, cache = root / "inputs/discs", root / "tools/cache"
            for option in ("--write-tables", "--write-linux"):
                for folder in (discs, cache):
                    for dest in (folder / "out", folder.parent):
                        command = ["build-release.sh", "--both-releases", "--discs", str(discs), "--cache",
                                   str(cache), option, str(dest)]
                        with self.subTest(option=option, dest=dest), patch.object(sys, "argv", command), \
                             patch.object(release, "python_pins", return_value=[]), \
                             patch.object(release.release_inputs, "disc_image", return_value=discs / "disc.bin"), \
                             patch.object(release, "fetch") as fetch, patch.object(release, "run") as run, \
                             contextlib.redirect_stderr(io.StringIO()) as err:
                            self.assertEqual(release.main(), 1)
                            self.assertIn(f"{option} {dest} overlaps {folder}", err.getvalue())
                            fetch.assert_not_called()
                            run.assert_not_called()
                            self.assertFalse(dest.exists())

    def test_write_tables_makes_tables_and_no_asset(self):
        status, fetch, builder, build, free = self.main("--discs", "d", "--cache", "cache", "--write-tables", "tables",
                                                        "--scratch", "s")
        self.assertEqual(status, 0)
        for call in (fetch, builder, build, free):
            call.assert_not_called()
        self.assertEqual(self.tables.call_args.args[0].write_tables, Path("tables"))
        self.assertEqual(self.tables.call_args.args[0].region, "us")
        self.assertEqual(self.main("--discs", "d", "--write-tables", "tables", "--region", "jp")[0], 0)
        self.assertEqual(self.tables.call_args.args[0].region, "jp")

    def test_write_linux_makes_one_regions_tarball_and_no_asset(self):
        status, fetch, builder, build, free = self.main("--discs", "d", "--cache", "cache", "--version", "2026.11.0",
                                                        "--region", "jp", "--write-linux", "local")
        self.assertEqual(status, 0)
        for call in (fetch, builder, build, free, self.tables):
            call.assert_not_called()
        args = self.linux.call_args.args[0]
        self.assertEqual((args.write_linux, args.region, self.linux.call_args.args[-1]),
                         (Path("local"), "jp", "v2026.11.0"))
        self.assertEqual(self.main("--discs", "d", "--cache", "cache", "--write-linux", "local")[0], 0)
        self.assertEqual(self.linux.call_args.args[0].region, "us")

    def test_write_linux_builds_and_packages_as_the_release_does(self):
        """build_linux_tarball(): the region's split from its disc, the executable with both engines by
        build-linux-executables.sh, linux_release.py package for that region in the builder, given the one build of
        both engines; only the tarball and its .sha256 reach the folder. A stage that still holds an executable of
        the Enhanced engine alone, or lacks an engine's state schema, is refused before anything is packaged."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            python, ubuntu, dest = root / "python", root / "ubuntu", root / "local"
            self.tools(python, ubuntu, root / "mingw")
            tag, calls, hosts = "v2026.11.0", [], []
            names = release.linux_release.release_names(tag)
            self.extra, self.lacks = (), None

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                calls.append(command)
                if command[0] == "/bin/bash":
                    self.installed(build / "jp-stage", extra=self.extra)
                    if self.lacks:
                        (build / "jp-stage" / self.lacks).unlink()
                else:
                    (out / names["tarball"]).write_bytes(b"tarball")
                    (out / names["sha256"]).write_text(f"{hashlib.sha256(b'tarball').hexdigest()}  {names['tarball']}\n")
                    if self.stray:  # anything else the packaging left is refused, and nothing is written
                        (out / "stray.txt").write_text("more")

            def host(*argv, **kwargs):
                hosts.append([str(a) for a in argv[-5:]])

            args = argparse.Namespace(discs=root / "discs", write_linux=dest, scratch=root, region="jp",
                                      both_releases=False)
            for self.stray in (True, False):
                calls.clear()
                with patch.object(release.release_inputs, "disc_image", return_value=root / "jp.bin"), \
                     patch.object(release.release_inputs, "copy_tree"), \
                     patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "run", side_effect=host), patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                    if self.stray:
                        with self.assertRaisesRegex(release.ReleaseError, "complete release bundle"):
                            release.build_linux_tarball(args, root / "cache", python, ubuntu, tag)
                        self.assertFalse(dest.exists())
                        continue
                    release.build_linux_tarball(args, root / "cache", python, ubuntu, tag)
                    with self.assertRaisesRegex(release.ReleaseError, "already holds"):
                        release.build_linux_tarball(args, root / "cache", python, ubuntu, tag)
            self.assertEqual(sorted(p.name for p in dest.iterdir()), [names["tarball"], names["sha256"]])
            self.assertEqual(calls[0], ("/bin/bash", "/work/source/packaging/build-linux-executables.sh", "jp", tag))
            package = list(calls[1])
            self.assertEqual(package, ["python3", "-I", "-B", "/work/source/packaging/linux_release.py", "package",
                                       "--tag", tag, "--stage", "/work/build/jp-stage", "--out-dir", "/work/out",
                                       "--ver", "jp", "--build", "/work/build/jp-both"])  # one build, no other given
            self.assertIn(["tools/extract.py", "jp", "--image", str(root / "jp.bin"), "--check-image"], hosts)
            self.assertIn(["-s", "-B", "tools/configure.py", "jp"], [h[-4:] for h in hosts])
            self.assertFalse(list(root.glob(".xenogears-release-*")))
            # the stage is checked before the packaging: no second executable, both schemas
            args.write_linux = root / "refused"
            self.stray = False
            for self.extra, self.lacks, message in (
                    (("bin/xenogears-enhanced",), None, "the builder left bin/xenogears-enhanced"),
                    (("share/applications/xenogears-enhanced.desktop",), None, "left share/applications/xenogears-en"),
                    ((), "share/xenogears-pc/xenogears-enhanced.xgschema", "left no share/xenogears-pc/xenogears-en"),
                    ((), "share/xenogears-pc/xenogears.xgschema", "left no share/xenogears-pc/xenogears.xgschema")):
                calls.clear()
                with self.subTest(message=message), \
                     patch.object(release.release_inputs, "disc_image", return_value=root / "jp.bin"), \
                     patch.object(release.release_inputs, "copy_tree"), \
                     patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "run", side_effect=host), patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                    with self.assertRaisesRegex(release.ReleaseError, message):
                        release.build_linux_tarball(args, root / "cache", python, ubuntu, tag)
                    self.assertEqual([c[0] for c in calls], ["/bin/bash"])  # built, never packaged
                    self.assertFalse(args.write_linux.exists())

    def test_tree_digest_names_the_sources_not_the_tables(self):
        with tempfile.TemporaryDirectory() as temp:
            tree = Path(temp)
            (tree / "port/link-tables/us").mkdir(parents=True)
            (tree / "port/CMakeLists.txt").write_text("project")
            (tree / "a").write_text("b")
            first = release.release_inputs.tree_digest(tree)
            (tree / "port/link-tables/us/asm-layout.json").write_text("{}")
            self.assertEqual(release.release_inputs.tree_digest(tree), first)
            (tree / "port/link-tables.txt").write_text("")  # only the folder is left out
            second = release.release_inputs.tree_digest(tree)
            self.assertNotEqual(second, first)
            (tree / "port/link-tables.txt").unlink()
            (tree / "a").write_text("c")
            self.assertNotIn(release.release_inputs.tree_digest(tree), (first, second))
            (tree / "a").unlink()
            (tree / "ab").write_text("")  # a name and its bytes do not run together
            self.assertNotIn(release.release_inputs.tree_digest(tree), (first, second))

    def test_tree_digest_distinguishes_symlinks_from_regular_files(self):
        with tempfile.TemporaryDirectory() as temp:
            links = Path(temp) / "links"
            files = Path(temp) / "files"
            links.mkdir()
            files.mkdir()
            link = links / "entry"
            link.symlink_to("target")
            (files / "entry").write_bytes(b"link target")

            link_digest = release.release_inputs.tree_digest(links)
            self.assertNotEqual(link_digest, release.release_inputs.tree_digest(files))
            link.unlink()
            link.symlink_to("other-target")
            self.assertNotEqual(link_digest, release.release_inputs.tree_digest(links))

    def test_tree_digest_preserves_regular_file_encoding(self):
        with tempfile.TemporaryDirectory() as temp:
            tree = Path(temp)
            (tree / "subdir").mkdir()
            files = {"subdir/data": b"\x00\xff", "empty": b"", "subdir.txt": b"text"}
            for name, data in files.items():
                (tree / name).write_bytes(data)

            encoded = bytearray()
            for name in sorted(files):
                entry = name.encode() + b"\0" + hashlib.sha256(files[name]).digest()
                encoded.extend(len(entry).to_bytes(4, "big") + entry)
            self.assertEqual(release.release_inputs.tree_digest(tree), hashlib.sha256(encoded).hexdigest())

    def stage(self, root: Path, digest: str, record=True):
        """A Linux stage and a region's tables: each engine's set records the one executable."""
        stage, tables = self.installed(root / "stage"), root / "tables"
        rel = release.EXECUTABLE["linux"]
        for engine in release.ENGINES:
            folder = tables / release.TABLES_CONFIG["linux"].format(engine=engine)
            folder.mkdir(parents=True)
            if record:
                (folder / release.RECORD).write_text(release.json.dumps(
                    {"version": 1, "file": rel, "sha256": release.sha256(stage / rel), "sources": digest}))
        return stage, tables

    @staticmethod
    def made(stage: Path) -> str:
        return release.sha256(release.staged_executable(stage))

    def archive_of(self, path: Path, files: dict, links: dict | None = None, *, roots: dict | None = None) -> Path:
        """A Linux tarball with files and symbolic links under package/ by default."""
        import tarfile
        with tarfile.open(path, "w:gz") as archive:
            for rel, text in files.items():
                folder = (roots or {}).get(rel, "package")
                info = tarfile.TarInfo(f"{folder}/{rel}" if folder else rel)
                info.size = len(text.encode())
                archive.addfile(info, io.BytesIO(text.encode()))
            for rel, target in (links or {}).items():
                info = tarfile.TarInfo(f"package/{rel}")
                info.type, info.linkname = tarfile.SYMTYPE, target
                archive.addfile(info)
        return path

    def test_a_package_holds_the_one_executable_and_both_schemas(self):
        """packaged_executable() and packaged_windows(): the executable's SHA-256, from a package that holds each
        engine's state schema and nothing of an executable of the Enhanced engine alone."""
        import zipfile
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            exe, schemas = release.EXECUTABLE["linux"], release.SCHEMAS["linux"]
            good = {exe: "one executable", **{rel: rel for rel in schemas}, "share/doc/xenogears-pc/COPYING": "gpl"}
            tarball = self.archive_of(root / "linux.tar.gz", good)
            self.assertEqual(release.packaged_executable(tarball), hashlib.sha256(b"one executable").hexdigest())
            with self.subTest("executable and schemas under separate roots"), self.assertRaisesRegex(
                    release.ReleaseError, rf"linux\.tar\.gz.*original/{schemas[0]}"):
                split = {exe: good[exe], **{rel: good[rel] for rel in schemas}}
                release.packaged_executable(self.archive_of(tarball, split, roots={
                    exe: "binaries", schemas[0]: "original", schemas[1]: "enhanced"}))
            with self.subTest("file at archive root"), self.assertRaisesRegex(
                    release.ReleaseError, r"linux\.tar\.gz.*README"):
                release.packaged_executable(self.archive_of(tarball, {**good, "README": "read me"},
                                                           roots={"README": ""}))
            for label, files, links, message in (
                    ("second executable", {**good, "bin/xenogears-enhanced": "enhanced alone"}, None,
                     "linux.tar.gz holds bin/xenogears-enhanced: a release holds one executable with both engines"),
                    ("a link of its name", good, {"bin/xenogears-enhanced": "xenogears"}, "holds bin/xenogears-enhanced"),
                    ("its desktop entry", {**good, "share/applications/xenogears-enhanced.desktop": "entry"}, None,
                     "holds share/applications/xenogears-enhanced.desktop"),
                    ("no Enhanced schema", {k: v for k, v in good.items() if k != schemas[1]}, None,
                     f"holds no {schemas[1]}$"),
                    ("no Original schema", {k: v for k, v in good.items() if k != schemas[0]}, None,
                     f"holds no {schemas[0]}$"),
                    ("a schema that is a link", {k: v for k, v in good.items() if k != schemas[1]},
                     {schemas[1]: "xenogears.xgschema"}, f"holds no {schemas[1]}$"),
                    ("no executable", {k: v for k, v in good.items() if k != exe}, None, f"holds no {exe}$")):
                with self.subTest(label), self.assertRaisesRegex(release.ReleaseError, message):
                    release.packaged_executable(self.archive_of(root / "linux.tar.gz", files, links))
            tag, top = "v2026.11.0", "xenogears-pc-2026.11.0-windows-x64"
            exe, schemas = release.EXECUTABLE["windows"], release.SCHEMAS["windows"]
            good = {exe: "one executable", **{rel: rel for rel in schemas}, "SDL3.dll": "sdl"}

            def packed(files: dict) -> Path:
                with zipfile.ZipFile(root / "windows.zip", "w") as archive:
                    archive.writestr(f"{top}/", "")
                    for rel, text in files.items():
                        archive.writestr(f"{top}/{rel}", text)
                return root / "windows.zip"

            self.assertEqual(release.packaged_windows(packed(good), tag), hashlib.sha256(b"one executable").hexdigest())
            for label, files, message in (
                    ("second executable", {**good, "xenogears-enhanced.exe": "enhanced alone"},
                     "windows.zip holds xenogears-enhanced.exe: a release holds one executable with both engines"),
                    ("second executable in another case", {**good, "Xenogears-Enhanced.EXE": "enhanced alone"},
                     "windows.zip holds Xenogears-Enhanced.EXE: a release holds one executable"),
                    ("no Enhanced schema", {k: v for k, v in good.items() if k != schemas[1]}, f"holds no {schemas[1]}$"),
                    ("no Original schema", {k: v for k, v in good.items() if k != schemas[0]}, f"holds no {schemas[0]}$"),
                    ("no executable", {k: v for k, v in good.items() if k != exe}, f"holds no {exe}$")):
                with self.subTest(label), self.assertRaisesRegex(release.ReleaseError, message):
                    release.packaged_windows(packed(files), tag)

    def test_japanese_schemas_in_stages_and_packages(self):
        """Both required for four parts, neither allowed for one release, in a stage and in the archive."""
        import zipfile
        tag = "v2026.11.0"
        top = release.windows_release.release_names(tag)["folder"]
        for platform in ("linux", "windows"):
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                japanese = release.JP_SCHEMAS[platform]
                stage = self.installed(root / "stage", platform, extra=japanese)

                def package(four_part):
                    files = {p.relative_to(stage).as_posix(): p.read_text() for p in stage.rglob("*") if p.is_file()}
                    if platform == "linux":
                        archive = self.archive_of(root / "linux.tar.gz", files)
                        return release.packaged_executable(archive, four_part=four_part)
                    with zipfile.ZipFile(root / "windows.zip", "w") as archive:
                        for rel, text in files.items():
                            archive.writestr(f"{top}/{rel}", text)
                    return release.packaged_windows(root / "windows.zip", tag, four_part=four_part)

                exe = release.staged_executable(stage, platform, four_part=True)
                self.assertEqual(package(True), release.sha256(exe))
                for missing, extra in (japanese, japanese[::-1]):
                    (stage / missing).unlink()
                    for four, name in ((True, missing), (False, extra)):
                        with self.subTest(four=four, name=name):
                            with self.assertRaisesRegex(release.ReleaseError, re.escape(name)):
                                release.staged_executable(stage, platform, four_part=four)
                            with self.assertRaisesRegex(release.ReleaseError, re.escape(name)):
                                package(four)
                    (stage / missing).write_text(missing)
                if platform == "windows":
                    for rel in japanese:
                        (stage / rel).unlink()
                    other_case = japanese[0].upper()
                    (stage / other_case).write_text(other_case)
                    with self.assertRaisesRegex(release.ReleaseError, re.escape(other_case)):
                        release.staged_executable(stage, platform)
                    with self.assertRaisesRegex(release.ReleaseError, re.escape(other_case)):
                        package(False)

    def audited(self, seen: list, verdict: str = "payload ok: generated 0 runs/0 bytes", count: int = 25,
                what: str = "US, both engines"):
        """A stand-in for the auditor's process (subprocess.run in audit()): its command line kept, its two lines
        (tools/payloadcheck.py's heading says ", both engines" when it audits the executable as one with both)."""
        def run(argv, **kwargs):
            seen.append(argv)
            return subprocess.CompletedProcess(argv, 0, f"retail module data in exe ({what}): {count} module images, "
                                               f"runs of >= 16 bytes\n{verdict}\n", "")
        return run

    def test_linux_tables_are_one_audited_executable_recorded_with_both_engines_tables(self):
        """linux_tables(): build-linux-executables.sh --write-tables once, the one executable audited once against
        the build of both engines, recorded with the Original's and the Enhanced's tables, and that one build
        folder handed on (tools/link_tables.py takes both sets from it)."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            calls, audits = [], []
            self.without, self.extra = None, ()

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                calls.append(command)
                self.installed(build / "us-stage", extra=self.extra)
                self.both_build(build / "us-both", "us", "linux")
                if self.without:
                    (build / self.without).unlink()

            def tables(name="work"):
                work = root / name
                work.mkdir()
                with patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.subprocess, "run", side_effect=self.audited(audits)), \
                     contextlib.redirect_stdout(io.StringIO()) as said:
                    return work, release.linux_tables(work, root / "tree", root / "ubuntu", "v2026.11.0", "d1"), \
                        said.getvalue()

            made = hashlib.sha256(b"one executable").hexdigest()
            work, builds, said = tables()
            self.assertEqual(builds, [work / "tables/us-both"])
            self.assertEqual(calls, [("/bin/bash", "/work/source/packaging/build-linux-executables.sh", "us", "v2026.11.0",
                                      "--write-tables")])
            self.assertEqual(len(audits), 1)  # one executable, one audit
            self.assertEqual(audits[0][audits[0].index("python3"):], [
                "python3", "-E", "-s", "-B", "/work/source/tools/payloadcheck.py", "--exe", "/work/build/us-stage/bin/xenogears",
                "--build", "/work/build/us-both", "--ver", "us", "--dist"])
            record = {"version": 1, "file": "bin/xenogears", "sha256": made, "sources": "d1"}
            for folder in ("tables/us-both", "tables/us-both/enhanced"):
                self.assertEqual(json.loads((work / folder / "link-tables" / release.RECORD).read_text()), record)
            self.assertIn(f"Link tables: us linux {made} (25 module images; payload ok: ", said)
            # both engines' tables, each its own, or no record at all
            for n, (self.without, spoil, message) in enumerate((
                    ("us-both/enhanced/link-tables/config.txt", None, "Linux build wrote no link tables of the enhanced"),
                    ("us-both/link-tables/config.txt", None, "Linux build wrote no link tables of the original engine"),
                    (None, "us original-linux-x86_64\n", "tables of the enhanced engine are 'us original-linux-x86_64'"),
                    (None, "jp enhanced-linux-x86_64\n", "not 'us enhanced-linux-x86_64'"))):
                def spoiled(rootfs, tree, build, *command, out=None, writable=False, spoil=spoil):
                    builder(rootfs, tree, build, *command)
                    if spoil:
                        (build / "us-both/enhanced/link-tables/config.txt").write_text(spoil)
                work = root / f"tables{n}"
                work.mkdir()
                with self.subTest(message=message), patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "builder", side_effect=spoiled), \
                     patch.object(release.subprocess, "run", side_effect=self.audited(audits)), \
                     contextlib.redirect_stdout(io.StringIO()), self.assertRaisesRegex(release.ReleaseError, message):
                    release.linux_tables(work, root / "tree", root / "ubuntu", "v2026.11.0", "d1")
                self.assertFalse(list(work.rglob(release.RECORD)))
            # a stage with a second executable is refused before the audit; a failed audit records nothing
            self.without, self.extra = None, ("bin/xenogears-enhanced",)
            audits.clear()
            with self.assertRaisesRegex(release.ReleaseError, "the builder left bin/xenogears-enhanced"):
                tables(name="second")
            self.assertEqual(audits, [])
            self.extra = ()
            for n, (what, auditor) in enumerate((
                    ("a verdict that is not ok", self.audited(audits, "payload FAIL: 1 run")),
                    ("audited as an executable of one engine", self.audited(audits, what="US")),
                    ("another region's images", self.audited(audits, what="JP, both engines")),
                    ("not every module image", self.audited(audits, count=24)))):
                work = root / f"failed{n}"
                work.mkdir()
                with self.subTest(what=what), patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.subprocess, "run", side_effect=auditor), \
                     contextlib.redirect_stdout(io.StringIO()), \
                     self.assertRaisesRegex(release.ReleaseError, "payload audit of the us xenogears FAILED"):
                    release.linux_tables(work, root / "tree", root / "ubuntu", "v2026.11.0", "d1")
                self.assertFalse(list(work.rglob(release.RECORD)))

    def test_four_part_linux_tables_are_audited_as_both_releases_and_record_all_four_sets(self):
        """linux_tables() of the US build around the four parts (its cache says XG_BOTH_RELEASES): the one executable
        audited once as both engines of both releases, against both discs' module images, then recorded with all
        four sets (engine_folders(folder, four_part=True)). Audited as an executable of one release, or against one
        disc's images, it has not passed and nothing is recorded."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            counts = {"us": 25, "jp": 24}

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                self.installed(build / "us-stage", extra=release.JP_SCHEMAS["linux"])
                self.four_part_build(build / "us-both", "linux")
                (build / "us-both/CMakeCache.txt").write_text(self.FOUR_PART_CACHE)

            def tables(name, auditor):
                work = root / name
                work.mkdir()
                with patch.object(release.release_inputs, "module_count",
                                  side_effect=lambda tree, region: counts[region]), \
                     patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.subprocess, "run", side_effect=auditor), \
                     contextlib.redirect_stdout(io.StringIO()) as said:
                    return work, release.linux_tables(work, root / "tree", root / "ubuntu", "v2026.11.0", "d1"), \
                        said.getvalue()

            both = "US and JP, both engines of both releases"
            audits = []
            work, builds, said = tables("four", self.audited(audits, count=49, what=both))
            folder = work / "tables/us-both"
            self.assertEqual(builds, [folder])
            self.assertEqual(len(audits), 1)  # one executable, one audit
            self.assertEqual(audits[0][audits[0].index("python3"):], [
                "python3", "-E", "-s", "-B", "/work/source/tools/payloadcheck.py", "--exe", "/work/build/us-stage/bin/xenogears",
                "--build", "/work/build/us-both", "--ver", "us", "--dist"])
            made = hashlib.sha256(b"one executable").hexdigest()
            record = {"version": 1, "file": "bin/xenogears", "sha256": made, "sources": "d1", "releases": ["us", "jp"]}
            folders = release.engine_folders(folder, four_part=True)
            self.assertEqual(list(folders), ["original", "enhanced", "jp-original", "jp-enhanced"])
            for key, part in folders.items():
                self.assertEqual(json.loads((part / "link-tables" / release.RECORD).read_text()), record, key)
            self.assertEqual(len(list(work.rglob(release.RECORD))), 4)
            self.assertIn(f"Link tables: us linux {made} (49 module images; payload ok: ", said)
            for n, (what, auditor) in enumerate((
                    ("audited as one release's executable", self.audited(audits, count=49)),
                    ("one disc's images, as one release", self.audited(audits, count=25)),
                    ("one disc's images", self.audited(audits, count=25, what=both)),
                    ("another region's images", self.audited(audits, count=49, what="JP, both engines")))):
                with self.subTest(what=what), \
                     self.assertRaisesRegex(release.ReleaseError, "payload audit of the us xenogears FAILED"):
                    tables(f"failed{n}", auditor)
                self.assertFalse(list((root / f"failed{n}").rglob(release.RECORD)))
            # the audit of four parts is the US build's
            with self.assertRaisesRegex(release.ReleaseError, "the build around the four parts is the US build"):
                release.audit(root / "ubuntu", root / "tree", root / "tables", "jp", 49, four_part=True)

    def four_part_build(self, build: Path, platform: str) -> Path:
        """The US build around the four parts (XG_BOTH_RELEASES) with its tables written: the US pair in it and in
        enhanced/, the Japanese release's in jp/ and jp-enhanced/ (port/CMakeLists.txt)."""
        self.both_build(build, "us", platform)
        for engine in release.ENGINES:
            self.tables_of(build / release.JP_PARTS[engine], "jp", platform, engine)
        return build

    def test_four_part_tables_record_the_one_executable_with_all_four_sets(self):
        """record_tables(four_part=True): the US pair and the Japanese release's two (jp/, jp-enhanced/), each
        saying its region, engine and platform, all recorded with the one executable; a JP set missing or naming
        another region or engine is refused, naming jp, the engine and the platform, and nothing is recorded."""
        self.assertEqual(release.engine_folders(Path("b"), four_part=True),
                         {"original": Path("b"), "enhanced": Path("b/enhanced"),
                          "jp-original": Path("b/jp"), "jp-enhanced": Path("b/jp-enhanced")})
        made = hashlib.sha256(b"one executable").hexdigest()
        for platform in release.PLATFORMS:
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                build = self.four_part_build(Path(temp) / "both", platform)
                release.record_tables(release.engine_folders(build, four_part=True), platform, "us", made, "d1",
                                      four_part=True)
                record = {"version": 1, "file": release.EXECUTABLE[platform], "sha256": made, "sources": "d1",
                          "releases": ["us", "jp"]}
                recorded = {str(p.parent.parent.relative_to(build)): json.loads(p.read_text())
                            for p in build.rglob(release.RECORD)}
                self.assertEqual(recorded, {".": record, "enhanced": record, "jp": record, "jp-enhanced": record})
        name = {"linux": "Linux", "windows": "Windows"}
        for platform in release.PLATFORMS:
            config = release.TABLES_CONFIG[platform]
            for folder, spoil, message in (
                    ("jp-enhanced", None, f"{name[platform]} build wrote no link tables of the jp enhanced engine$"),
                    ("jp", None, f"{name[platform]} build wrote no link tables of the jp original engine$"),
                    ("jp", f"us {config.format(engine='original')}\n",
                     f"{name[platform]} build's link tables of the jp original engine are "
                     f"'us {config.format(engine='original')}', not 'jp {config.format(engine='original')}'"),
                    ("jp-enhanced", f"jp {config.format(engine='original')}\n",
                     f"link tables of the jp enhanced engine are 'jp {config.format(engine='original')}', "
                     f"not 'jp {config.format(engine='enhanced')}'"),
                    ("jp", f"jp {release.TABLES_CONFIG['linux' if platform == 'windows' else 'windows'].format(engine='original')}\n",
                     f"not 'jp {config.format(engine='original')}'")):
                with self.subTest(platform=platform, message=message), tempfile.TemporaryDirectory() as temp:
                    build = self.four_part_build(Path(temp) / "both", platform)
                    if spoil:
                        (build / folder / "link-tables/config.txt").write_text(spoil)
                    else:
                        shutil.rmtree(build / folder)
                    with self.assertRaisesRegex(release.ReleaseError, message):
                        release.record_tables(release.engine_folders(build, four_part=True), platform, "us", made, "d1",
                                              four_part=True)
                    self.assertFalse(list(build.rglob(release.RECORD)))
        # the build around the four parts is the US one
        with tempfile.TemporaryDirectory() as temp:
            build = self.four_part_build(Path(temp) / "both", "linux")
            with self.assertRaisesRegex(release.ReleaseError, "link tables of four parts for jp: the build around"):
                release.record_tables(release.engine_folders(build, four_part=True), "linux", "jp", made, "d1",
                                      four_part=True)
            self.assertFalse(list(build.rglob(release.RECORD)))

    def test_one_region_record_bytes(self):
        for platform, name in (("linux", "bin/xenogears"), ("windows", "xenogears.exe")):
            for region in ("us", "jp"):
                with self.subTest(platform=platform, region=region), tempfile.TemporaryDirectory() as temp:
                    build = self.both_build(Path(temp), region, platform)
                    folders = release.engine_folders(build)
                    release.record_tables(folders, platform, region, "abc", "d1")
                    expected = f'{{"file": "{name}", "sha256": "abc", "sources": "d1", "version": 1}}\n'.encode()
                    for folder in folders.values():
                        self.assertEqual((folder / "link-tables/executable.json").read_bytes(), expected)

    def test_one_region_tables_ignore_the_japanese_parts(self):
        """Without four_part nothing changes: the region's two sets are required and recorded, folders of the
        Japanese parts are neither read nor recorded, even when absent or naming another region."""
        made = hashlib.sha256(b"one executable").hexdigest()
        with tempfile.TemporaryDirectory() as temp:
            build = self.four_part_build(Path(temp) / "both", "linux")
            (build / "jp/link-tables/config.txt").write_text("us original-linux-x86_64\n")
            shutil.rmtree(build / "jp-enhanced")
            release.record_tables(release.engine_folders(build), "linux", "us", made, "d1")
            self.assertEqual(sorted(str(p.parent.parent.relative_to(build)) for p in build.rglob(release.RECORD)),
                             [".", "enhanced"])

    def test_four_part_windows_tables_name_one_executable(self):
        """windows_tables(four_part=True): the Japanese release's two sets are required beside the US pair, all
        four naming the one executable's installed bytes; a JP set naming another SHA-256 is refused before any
        record is written."""
        made = hashlib.sha256(b"one executable").hexdigest()
        other = hashlib.sha256(b"another executable").hexdigest()
        exe = release.EXECUTABLE["windows"]
        record = {"version": 1, "file": exe, "sha256": made, "sources": "d1", "releases": ["us", "jp"]}
        for label, sums, without, message in (
                ("all four", {}, None, None),
                ("jp original names another", {"jp-original": other}, None,
                 f"name more than one executable \\(the jp original engine's {other}, not the original engine's "
                 f"{made}\\): all four parts, us and jp, are in the one {exe}"),
                ("both jp name another", {"jp-original": other, "jp-enhanced": other}, None,
                 f"the jp original engine's {other}, the jp enhanced engine's {other}, not"),
                ("no jp enhanced", {}, "jp-enhanced", "Windows build wrote no link tables of the jp enhanced engine$")):
            with self.subTest(label=label), tempfile.TemporaryDirectory() as temp:
                build = self.four_part_build(Path(temp) / "both", "windows")
                found = {key: (folder, sums.get(key, made))
                         for key, folder in release.engine_folders(build, four_part=True).items() if key != without}
                with contextlib.redirect_stdout(io.StringIO()):
                    if message:
                        with self.assertRaisesRegex(release.ReleaseError, message):
                            release.windows_tables(found, "us", "d1", made, "x.zip", four_part=True)
                        self.assertFalse(list(build.rglob(release.RECORD)))
                        continue
                    release.windows_tables(found, "us", "d1", made, "x.zip", four_part=True)
                recorded = {str(p.parent.parent.relative_to(build)): json.loads(p.read_text())
                            for p in build.rglob(release.RECORD)}
                self.assertEqual(recorded, {".": record, "enhanced": record, "jp": record, "jp-enhanced": record})
        # without four_part the region's two are enough and the message is the one-region one
        with tempfile.TemporaryDirectory() as temp:
            build = self.four_part_build(Path(temp) / "both", "windows")
            found = {engine: (folder, made) for engine, folder in release.engine_folders(build).items()}
            with contextlib.redirect_stdout(io.StringIO()):
                release.windows_tables(found, "us", "d1", made, "x.zip")
            self.assertEqual(sorted(str(p.parent.parent.relative_to(build)) for p in build.rglob(release.RECORD)),
                             [".", "enhanced"])
            found["enhanced"] = (found["enhanced"][0], other)
            with self.assertRaisesRegex(release.ReleaseError, "name two executables .* both engines are in the one"):
                release.windows_tables(found, "us", "d1", made, "x.zip")

    def test_linux_package_late_checksum_collision(self):
        linux = release.linux_release
        tag = "v2026.11.0"
        names = linux.release_names(tag)
        competing = b"competing checksum\n"
        publish = linux.publish
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            stage = self.installed(root / "stage")
            out = root / "out"
            out.mkdir()
            tarball = out / names["tarball"]
            checksum = out / names["sha256"]
            files = [{"rel": rel, "data": (stage / rel).read_bytes(), "sha256": release.sha256(stage / rel),
                      "mode": linux.EXE_MODE if rel == linux.EXECUTABLE else linux.FILE_MODE}
                     for rel in (linux.EXECUTABLE, *linux.SCHEMAS)]

            def publish_with_competitor(tmp, dest, written):
                if dest == checksum:
                    self.assertTrue(tarball.is_file())
                    with dest.open("xb") as other:
                        other.write(competing)
                publish(tmp, dest, written)

            with patch.object(linux, "read_stage", return_value=files), \
                 patch.object(linux, "audit_build", return_value=root / "build"), \
                 patch.object(linux, "audit", return_value=[]), \
                 patch.object(linux, "check_schemas", return_value=[]), \
                 patch.object(linux, "publish", side_effect=publish_with_competitor), \
                 contextlib.redirect_stderr(io.StringIO()) as stderr, contextlib.redirect_stdout(io.StringIO()):
                status = linux.main([
                    "package", "--tag", tag, "--stage", str(stage), "--out-dir", str(out),
                    "--ver", "us", "--build", str(root / "build"),
                ])

            diagnostic = stderr.getvalue()
            self.assertEqual(status, 1, diagnostic)
            self.assertIn(f"linux_release: {checksum} appeared while packaging; it is not overwritten", diagnostic)
            self.assertIn(f"wrote and then removed {tarball.name}", diagnostic)
            self.assertEqual(checksum.read_bytes(), competing)
            self.assertEqual(list(out.iterdir()), [checksum])

    def test_linux_schema_cleanup_failure(self):
        linux = release.linux_release
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            stage = self.installed(root / "stage")
            out, tag = root / "out", "v2026.11.0"
            names = linux.release_names(tag)
            files = [{"rel": rel, "data": (stage / rel).read_bytes(), "sha256": release.sha256(stage / rel),
                      "mode": linux.EXE_MODE if rel == linux.EXECUTABLE else linux.FILE_MODE}
                     for rel in (linux.EXECUTABLE, *linux.SCHEMAS)]
            verifier = root / "state_schema.py"
            verifier.write_text("print('verified')\n")
            remaining = []
            rmtree = shutil.rmtree

            def fail_schema_cleanup(path, *args, **kwargs):
                if Path(path).name.startswith("xenogears-pc-schema-"):
                    remaining.append(Path(path))
                    return
                rmtree(path, *args, **kwargs)

            try:
                with patch.object(linux, "read_stage", return_value=files), \
                     patch.object(linux, "audit_build", return_value=root / "build"), \
                     patch.object(linux, "audit", return_value=["payload ok"]), \
                     patch.object(linux, "SCHEMA_TOOL", verifier), patch.object(linux, "SCHEMA_TOOL_FILES", (verifier,)), \
                     patch.object(linux, "CHECKOUT", root), \
                     patch.object(linux.shutil, "rmtree", side_effect=fail_schema_cleanup), \
                     contextlib.redirect_stderr(io.StringIO()) as stderr, contextlib.redirect_stdout(io.StringIO()):
                    status = linux.main([
                        "package", "--tag", tag, "--stage", str(stage), "--out-dir", str(out),
                        "--ver", "us", "--build", str(root / "build"),
                    ])
                diagnostic = stderr.getvalue()
                self.assertEqual(len(remaining), 2)
                self.assertEqual(status, 1, diagnostic)
                for scratch in remaining:
                    self.assertTrue(scratch.is_dir())
                    self.assertIn(f"the temporary folder {scratch} could not be removed", diagnostic)
                self.assertFalse(out.exists())
                self.assertFalse(list(root.rglob(names["tarball"])))
                self.assertFalse(list(root.rglob(names["sha256"])))
            finally:
                for scratch in remaining:
                    rmtree(scratch)

    def test_linux_release_records_only_the_executable_shared_by_both_packages(self):
        """The Ubuntu builder supplies both packages and both link-table configurations in one build."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            tag, exe = "v2026.11.0", release.EXECUTABLE["linux"]
            tarball = release.linux_release.release_names(tag)["tarball"]
            deb = "xenogears-pc_2026.11.0_amd64.deb"
            good = {exe: "one executable", **{name: name for name in release.SCHEMAS["linux"]}}

            for label, changed, message in (
                    ("both packages match", None, None),
                    ("DEB differs", "deb", "differs from the bytes packaged"),
                    ("tarball differs", "tarball", "differs from the bytes packaged"),
                    ("no Enhanced tables", "tables", "wrote no link tables of the enhanced engine")):
                with self.subTest(label=label):
                    work = root / label
                    out = work / "out"
                    out.mkdir(parents=True)

                    def builder(ubuntu, tree, build, *command, out):
                        self.installed(build / "us-stage")
                        deb_stage = self.installed(build / "stage/usr")
                        build_folder = self.both_build(build / "both", "us", "linux")
                        if changed == "tables":
                            (build_folder / "enhanced/link-tables/config.txt").unlink()
                        if changed == "deb":
                            (deb_stage / exe).write_text("other bytes")
                        files = {**good, exe: "other bytes"} if changed == "tarball" else good
                        self.archive_of(out / tarball, files)

                    with patch.object(release, "run") as prepare, \
                         patch.object(release.release_inputs, "module_count", return_value=25), \
                         patch.object(release, "builder", side_effect=builder) as build, \
                         contextlib.redirect_stdout(io.StringIO()):
                        args = (work, root / "tree", root / "python", root / "ubuntu", {"us": root / "disc"},
                                tag, deb, out, "sources")
                        if message:
                            with self.assertRaisesRegex(release.ReleaseError, message):
                                release.build_linux(*args)
                            self.assertFalse(list(work.rglob(release.RECORD)))
                        else:
                            folder = release.build_linux(*args)
                            self.assertEqual(folder, work / "linux/both")
                            record = {"version": 1, "file": exe, "sha256": hashlib.sha256(b"one executable").hexdigest(),
                                      "sources": "sources"}
                            for engine in release.engine_folders(folder).values():
                                self.assertEqual(json.loads((engine / "link-tables" / release.RECORD).read_text()),
                                                 record)
                        self.assertEqual(prepare.call_count, 2)  # the single disc split and configure
                        build.assert_called_once_with(
                            root / "ubuntu", root / "tree", work / "linux", "/bin/bash",
                            "/work/source/packaging/build-linux-release.sh", tag, deb, out=out)

    def test_linux_release_refuses_the_wrong_number_of_parts_before_checking_the_stage(self):
        for requested in (True, False):
            with self.subTest(requested=requested), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                images = {"us": root / "us.bin"}
                if requested:
                    images["jp"] = root / "jp.bin"

                def builder(ubuntu, tree, build, *command, out):
                    (build / "both").mkdir()
                    cache = "XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=OFF\n" if requested else self.FOUR_PART_CACHE
                    (build / "both/CMakeCache.txt").write_text(cache)

                message = ("--both-releases.*Linux.*four parts" if requested
                           else "Linux.*four parts without --both-releases")
                with patch.object(release, "run"), patch.object(release, "builder", side_effect=builder), \
                     patch.object(release.release_inputs, "module_count", return_value=25), \
                     patch.object(release, "staged_executable") as stage, contextlib.redirect_stdout(io.StringIO()), \
                     self.assertRaisesRegex(release.ReleaseError, message):
                    release.build_linux(root, root / "tree", root / "py", root / "ubuntu", images, "v2026.11.0",
                                        "package.deb", root / "out", "digest", both_releases=requested)
                stage.assert_not_called()
                self.assertFalse(list(root.rglob(release.RECORD)))

    def test_windows_executable_is_one_build_of_both_engines(self):
        """windows_executable(): tools/build_windows.sh --dist --engine both in the Windows builder, and a stage
        with the one executable and both schemas; a stage that still holds the second executable is refused."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            ran = []
            self.extra = ()

            def builder(mingw, work, cache, *command):
                ran.append(command)
                self.installed(work / "windows-stage", "windows", extra=self.extra)

            with patch.object(release, "windows_builder", side_effect=builder):
                stage = release.windows_executable(root, root / "mingw", root / "cache", "jp", "v2026.12.08.1", audit=False,
                                                   tables=False)
                self.assertEqual(stage, root / "windows-stage")
                self.assertEqual(ran[-1], ("bash", "/work/w/tree/tools/build_windows.sh", "--jp", "--dist", "--release",
                                           "2026.12.08.1", "--no-audit", "--engine", "both", "/work/w/windows-stage"))
                release.windows_executable(root, root / "mingw", root / "cache", "us", "v2026.12.08.1", audit=True, tables=True)
                self.assertEqual(ran[-1], ("bash", "/work/w/tree/tools/build_windows.sh", "--dist", "--release",
                                           "2026.12.08.1", "--write-tables", "--engine", "both", "/work/w/windows-stage"))
                self.extra = ("xenogears-enhanced.exe",)
                with self.assertRaisesRegex(release.ReleaseError, "the Windows builder left xenogears-enhanced.exe"):
                    release.windows_executable(root, root / "mingw", root / "cache", "us", "v2026.12.08.1", audit=True, tables=True)
                (root / "windows-stage/xenogears-enhanced.exe").unlink()
                self.extra = ()
                (root / "windows-stage/xenogears-enhanced.xgschema").unlink()
                with patch.object(self, "installed"), \
                     self.assertRaisesRegex(release.ReleaseError, "Windows builder left no xenogears-enhanced.xgschema"):
                    release.windows_executable(root, root / "mingw", root / "cache", "us", "v2026.12.08.1", audit=True, tables=True)

    def test_windows_executable_option_and_four_part_table_build(self):
        """The option reaches tools/build_windows.sh only on request. A build for tables can already be four parts."""
        for requested in (False, True):
            with self.subTest(requested=requested), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                build = root / "tree/build/pc/win-us-dist"
                build.mkdir(parents=True)
                (build / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
                stage = self.installed(root / "windows-stage", "windows", extra=self.JP_SCHEMAS)
                args = root, root / "mingw", root / "cache", "us", "v2026.12.08.1"
                with patch.object(release, "windows_builder") as builder:
                    self.assertEqual(release.windows_executable(*args, audit=True, tables=True,
                                                                both_releases=requested), stage)
                    more = ["--both-releases"] if requested else []
                    builder.assert_called_once_with(root / "mingw", root, root / "cache", "bash",
                                                    "/work/w/tree/tools/build_windows.sh", "--dist", "--release",
                                                    "2026.12.08.1", "--write-tables", "--engine", "both", *more,
                                                    "/work/w/windows-stage")
                    (stage / self.JP_SCHEMAS[1]).unlink()
                    with self.assertRaisesRegex(release.ReleaseError, "left no xenogears-enhanced-jp.xgschema"):
                        release.windows_executable(*args, audit=True, tables=True, both_releases=requested)
                    if requested:
                        (build / "CMakeCache.txt").write_text("XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=OFF\n")
                        with self.assertRaisesRegex(release.ReleaseError, "--both-releases.*Windows.*four parts"):
                            release.windows_executable(*args, audit=True, tables=True, both_releases=True)
                    else:
                        with self.assertRaisesRegex(release.ReleaseError,
                                                    "Windows.*four parts without --both-releases"):
                            release.windows_executable(*args, audit=False, tables=False)

    def test_write_tables_takes_both_sets_of_each_platforms_one_build(self):
        """build_tables(): the Linux build of both engines and the Windows one (build/pc/win-<region>-dist of the
        private tree, its Enhanced engine's tables in enhanced/), each recorded with its one executable and handed
        to tools/link_tables.py as one build folder."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            python, ubuntu, mingw = root / "python", root / "ubuntu", root / "mingw"
            self.tools(python, ubuntu, mingw)
            seen = {}
            self.half = True

            def linux(work, tree, ubuntu_, tag, digest, region="us", both_releases=False):
                self.assertFalse(both_releases)
                seen["linux"] = region
                return [work / "tables" / f"{region}-both"]

            def windows(work, mingw_, cache, region, tag, *, audit, tables, both_releases=False):
                self.assertFalse(both_releases)
                seen["windows"] = (region, tag, audit, tables)
                build = self.both_build(work / "tree/build/pc" / f"win-{region}-dist", region, "windows")
                if not self.half:
                    shutil.rmtree(build / "enhanced")
                return self.installed(work / "windows-stage", "windows")

            def gather(work, tree, py, builds, region, four_part=False):
                seen["builds"] = [str(b.relative_to(work)) for b in builds]
                seen["region"] = region
                seen["four_part"] = four_part
                seen["records"] = {str(p.parent.parent.relative_to(tree / "build/pc")): json.loads(p.read_text())
                                   for p in sorted((tree / "build/pc").rglob(release.RECORD))}
                return work / "link-tables"

            args = argparse.Namespace(discs=root / "discs", write_tables=root / "out", scratch=root, region="jp",
                                      both_releases=False)
            for self.half in (True, False):
                with patch.object(release.release_inputs, "disc_image", return_value=root / "jp.bin"), \
                     patch.object(release.release_inputs, "copy_tree"), \
                     patch.object(release.release_inputs, "tree_digest", return_value="d1"), \
                     patch.object(release.shutil, "which", return_value="bwrap"), \
                     patch.object(release, "run") as ran, \
                     patch.object(release, "linux_tables", side_effect=linux), \
                     patch.object(release, "windows_executable", side_effect=windows), \
                     patch.object(release, "gather_tables", side_effect=gather), \
                     patch.object(release, "install_tables") as install, contextlib.redirect_stdout(io.StringIO()):
                    if self.half:
                        release.build_tables(args, root / "cache", python, ubuntu, mingw, "v2026.11.0")
                    else:
                        seen.clear()
                        with self.assertRaisesRegex(release.ReleaseError, "Windows build wrote no link tables of the "
                                                                          "enhanced engine"):
                            release.build_tables(args, root / "cache", python, ubuntu, mingw, "v2026.11.0")
                        self.assertNotIn("builds", seen)  # nothing gathered
                        install.assert_not_called()
                        continue
                commands = [c.args[c.args.index("--") + 1:] for c in ran.call_args_list if c.args[0] == "bwrap"]
                self.assertEqual(commands, [
                    (python / "bin/python3", "-E", "-s", "-B", "tools/extract.py", "jp", "--image", root / "jp.bin",
                     "--check-image"),
                    (python / "bin/python3", "-E", "-s", "-B", "tools/configure.py", "jp")])
                self.assertEqual((seen["linux"], seen["windows"], seen["region"]), ("jp", ("jp", "v2026.11.0", True, True), "jp"))
                self.assertIs(seen["four_part"], False)  # one region, as before
                self.assertEqual(seen["builds"], ["tables/jp-both", "tree/build/pc/win-jp-dist"])
                record = {"version": 1, "file": "xenogears.exe", "sources": "d1",
                          "sha256": hashlib.sha256(b"one executable").hexdigest()}
                self.assertEqual(seen["records"], {"win-jp-dist": record, "win-jp-dist/enhanced": record})
                install.assert_called_once()

    def test_gathered_tables_must_hold_both_engines_of_both_platforms(self):
        """gather_tables(): tools/link_tables.py on the builds, then every configuration a release's executables
        link from, each with its executable's record."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            configs = [release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES]
            self.gathered, ran = configs, []

            def gathers(*argv, **kwargs):
                ran.append([str(a) for a in argv])
                dest = Path(argv[-1])
                for config in self.gathered:
                    (dest / "us" / config).mkdir(parents=True, exist_ok=True)
                    (dest / "us" / config / "facts.json").write_text("{}")
                    if config != self.unrecorded:
                        (dest / "us" / config / release.RECORD).write_text("{}")

            builds = [root / "tables/us-both", root / "windows/original", root / "windows/enhanced"]
            self.unrecorded = None
            with patch.object(release, "run", side_effect=gathers):
                self.assertEqual(release.gather_tables(root, root / "tree", root / "python", builds, "us"),
                                 root / "link-tables")
                self.assertEqual(ran[0][-6:], [str(root / "tree/tools/link_tables.py"), *map(str, builds), "--dest",
                                               str(root / "link-tables")])
                for missing in configs:
                    shutil.rmtree(root / "link-tables")
                    self.gathered = [c for c in configs if c != missing]
                    with self.subTest(missing=missing), \
                         self.assertRaisesRegex(release.ReleaseError, f"hold no us {missing} with its executable's record"):
                        release.gather_tables(root, root / "tree", root / "python", builds, "us")
                shutil.rmtree(root / "link-tables")
                self.gathered, self.unrecorded = configs, "enhanced-linux-x86_64"
                with self.assertRaisesRegex(release.ReleaseError, "hold no us enhanced-linux-x86_64 with its executable"):
                    release.gather_tables(root, root / "tree", root / "python", builds, "us")

    def fake_gather(self, regions: dict[str, list[str]]):
        """tools/link_tables.py as run() stands in for it: each region's layout and each configuration's facts and
        record, the configuration's name in its facts (one set per engine, each its own)."""
        def gathers(*argv, **kwargs):
            dest = Path(argv[-1])
            for region, configs in regions.items():
                (dest / region).mkdir(parents=True, exist_ok=True)
                (dest / region / "asm-layout.json").write_text(f"{region} layout")
                for config in configs:
                    (dest / region / config / "srcdata").mkdir(parents=True, exist_ok=True)
                    (dest / region / config / "facts.json").write_text(f"{region} {config}")
                    (dest / region / config / "srcdata/main.json").write_text(f"{region} {config} plan")
                    (dest / region / config / release.RECORD).write_text("{}")
        return gathers

    def archived(self, asset: Path) -> dict[str, str]:
        import tarfile
        with tarfile.open(asset) as archive:
            return {m.name: archive.extractfile(m).read().decode() for m in archive.getmembers() if m.isfile()}

    def test_four_part_tables_asset_carries_both_regions(self):
        """A US-outer build of four parts: the asset holds the US layout and both engines' tables under
        link-tables/us/ and the Japanese release's layout and both engines' tables under link-tables/jp/."""
        configs = [release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES]
        with tempfile.TemporaryDirectory() as temp:
            root, tag = Path(temp), "v2026.11.0"
            (root / "pending").mkdir()
            builds = [root / "tables/us-both", root / "windows/original", root / "windows/enhanced"]
            with patch.object(release, "run", side_effect=self.fake_gather({"us": configs, "jp": configs})):
                staged = release.gather_tables(root, root / "tree", root / "python", builds, "us", four_part=True)
            release.pack_tables(staged, root / "pending", tag)
            files = self.archived(root / "pending" / release.tables_asset(tag))
            for region in ("us", "jp"):
                self.assertEqual(files[f"link-tables/{region}/asm-layout.json"], f"{region} layout")
                for config in configs:
                    self.assertEqual(files[f"link-tables/{region}/{config}/facts.json"], f"{region} {config}")
                    self.assertIn(f"link-tables/{region}/{config}/{release.RECORD}", files)
                for platform in release.PLATFORMS:
                    original, enhanced = (files[f"link-tables/{region}/{release.TABLES_CONFIG[platform].format(engine=e)}"
                                                f"/facts.json"] for e in release.ENGINES)
                    self.assertNotEqual(original, enhanced)  # two engines, two sets
            self.assertEqual({name.split("/")[1] for name in files}, {"us", "jp"})
            # a four-part build is the US one around the parts
            with patch.object(release, "run", side_effect=self.fake_gather({"jp": configs})), \
                 self.assertRaisesRegex(release.ReleaseError, "four parts .* the US build"):
                release.gather_tables(root, root / "tree", root / "python", builds, "jp", four_part=True)

    def test_one_region_tables_asset_keeps_its_layout_without_stale_regions(self):
        """Without four parts the asset is one region's, as before, even when an earlier run left another region's
        tables in the folder they are gathered into; a build giving tables of a region not asked for is refused."""
        configs = [release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES]
        with tempfile.TemporaryDirectory() as temp:
            root, tag = Path(temp), "v2026.11.0"
            (root / "pending").mkdir()
            (root / "link-tables/jp/original-linux-x86_64").mkdir(parents=True)  # stale, from another run
            (root / "link-tables/jp/original-linux-x86_64/facts.json").write_text("stale")
            (root / "link-tables/jp/asm-layout.json").write_text("stale")
            builds = [root / "tables/us-both", root / "windows/original", root / "windows/enhanced"]
            with patch.object(release, "run", side_effect=self.fake_gather({"us": configs})):
                staged = release.gather_tables(root, root / "tree", root / "python", builds, "us")
            release.pack_tables(staged, root / "pending", tag)
            files = self.archived(root / "pending" / release.tables_asset(tag))
            self.assertEqual(set(files), {"link-tables/us/asm-layout.json",
                                          *(f"link-tables/us/{c}/{n}" for c in configs
                                            for n in ("facts.json", "srcdata/main.json", release.RECORD))})
            with patch.object(release, "run", side_effect=self.fake_gather({"us": configs, "jp": configs})), \
                 self.assertRaisesRegex(release.ReleaseError, "tables of jp too"):
                release.gather_tables(root, root / "tree", root / "python", builds, "us")

    def test_four_part_tables_without_a_japanese_engine_replace_nothing(self):
        """An input of four parts missing either Japanese engine is refused: the asset already packed stays as it
        was and no partial asset or checksum is written."""
        configs = [release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES]
        with tempfile.TemporaryDirectory() as temp:
            root, tag = Path(temp), "v2026.11.0"
            pending = root / "pending"
            pending.mkdir()
            builds = [root / "tables/us-both", root / "windows/original", root / "windows/enhanced"]
            with patch.object(release, "run", side_effect=self.fake_gather({"us": configs, "jp": configs})):
                release.pack_tables(release.gather_tables(root, root / "tree", root / "python", builds, "us",
                                                          four_part=True), pending, tag)
            before = {p.name: p.read_bytes() for p in pending.iterdir()}
            for engine in release.ENGINES:
                jp = [c for c in configs if not c.startswith(f"{engine}-")]
                with self.subTest(missing=engine), \
                     patch.object(release, "run", side_effect=self.fake_gather({"us": configs, "jp": jp})), \
                     self.assertRaisesRegex(release.ReleaseError, f"hold no jp {engine}-"):
                    release.pack_tables(release.gather_tables(root, root / "tree", root / "python", builds, "us",
                                                              four_part=True), pending, tag)
                self.assertEqual({p.name: p.read_bytes() for p in pending.iterdir()}, before)
            # nothing half-written when packing itself fails: the asset already there stays
            with patch.object(release.tarfile.TarFile, "addfile", side_effect=OSError("disk full")), \
                 self.assertRaises(OSError):
                release.pack_tables(root / "link-tables", pending, tag)
            self.assertEqual({p.name: p.read_bytes() for p in pending.iterdir()}, before)

    def test_release_packs_the_tables_its_own_builds_made(self):
        """build(): the Linux tables of a build that must be the packaged bytes and the Windows build's own tables,
        a set per engine that both name the one executable, whose bytes must be the .zip's, gathered as one asset."""
        import zipfile
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            python, ubuntu, mingw, out = root / "python", root / "ubuntu", root / "mingw", root / "out"
            self.tools(python, ubuntu, mingw)
            tag, seen = "v2026.11.0", {}
            top = "xenogears-pc-2026.11.0-windows-x64"
            exe = release.EXECUTABLE["windows"]

            def windows(work, tree, cache, py, builder, mingw_, discs, tag, pending, compiler, tables, both_releases):
                self.assertFalse(both_releases)
                seen["builder"] = mingw_
                with zipfile.ZipFile(pending / f"{top}.zip", "w") as packed:
                    for name in (exe, *release.SCHEMAS["windows"], *self.zip_more):
                        if name not in self.zip_less:
                            packed.writestr(f"{top}/{name}", self.zip_bytes.get(name, name))
                # packaging/build-windows-zip.sh --tables-out: <engine>/link-tables and <engine>/installed.sha256,
                # the same SHA-256 in both
                for engine in release.ENGINES:
                    if engine not in self.no_tables:
                        self.tables_of(tables / engine, "us", "windows", engine)
                    (tables / engine).mkdir(exist_ok=True)
                    (tables / engine / "installed.sha256").write_text(
                        hashlib.sha256(self.installed_bytes.get(engine, exe).encode()).hexdigest() + "\n")

            def linux(work, tree, python_, ubuntu_, images, tag, deb, pending, digest, both_releases):
                self.assertFalse(both_releases)
                self.assertEqual(images, {"us": root / "d"})
                seen["digest"] = digest
                return work / "linux/both"

            def steamdeck(work, tree, cache, builder, tag_, pending, four_part):
                self.assertFalse(four_part)
                self.assertEqual(seen["digest"], "d1")  # after the Linux tarball it is made of
                seen["steamdeck"] = (cache, builder, tag_, pending)

            def gather(work, tree, py, builds, region, four_part=False):
                seen["builds"] = [str(b.relative_to(work)) for b in builds]
                seen["region"] = region
                seen["four_part"] = four_part
                seen["records"] = {b.name: json.loads((b / "link-tables" / release.RECORD).read_text())
                                   for b in builds if (b / "link-tables" / release.RECORD).exists()}
                (work / "link-tables/us").mkdir(parents=True)
                (work / "link-tables/us/asm-layout.json").write_text("{}")
                return work / "link-tables"

            args = argparse.Namespace(discs=root / "discs", out=out, scratch=root, makensis=None, both_releases=False)
            self.zip_bytes, self.zip_more, self.zip_less, self.no_tables, self.installed_bytes = {}, (), (), (), {}
            context = lambda: (patch.object(release.release_inputs, "disc_image", return_value=root / "d"),  # noqa: E731
                               patch.object(release.release_inputs, "copy_tree"),
                               patch.object(release.release_inputs, "tree_digest", return_value="d1"),
                               patch.object(release.shutil, "which", return_value="tool"), patch.object(release, "run"),
                               patch.object(release, "build_windows", side_effect=windows),
                               patch.object(release, "build_linux", side_effect=linux),
                               patch.object(release, "build_steamdeck", side_effect=steamdeck),
                               patch.object(release, "linux_tables", side_effect=AssertionError("second Linux build")),
                               patch.object(release, "gather_tables", side_effect=gather),
                               contextlib.redirect_stdout(io.StringIO()))
            with contextlib.ExitStack() as stack:
                for cm in context():
                    stack.enter_context(cm)
                ran = stack.enter_context(patch.object(release, "run"))
                promote = stack.enter_context(patch.object(release, "promote"))
                ran_before_promote = 0

                def promoted(*_):
                    nonlocal ran_before_promote
                    ran_before_promote = len(ran.call_args_list)
                promote.side_effect = promoted
                release.build(args, root / "cache", python, ubuntu, mingw, tag)
            self.assertEqual(seen["builder"], mingw)
            self.assertEqual(seen["digest"], "d1")
            cache = root / "cache"
            self.assertEqual(seen["steamdeck"], (cache, release.steamdeck_builder(cache), tag, promote.call_args.args[0]))
            # the Linux build of both engines as one folder, the Windows tables as the two the .zip's script wrote
            self.assertEqual(seen["builds"], ["linux/both", "windows-tables/original", "windows-tables/enhanced"])
            self.assertEqual(seen["region"], "us")
            self.assertIs(seen["four_part"], False)  # one region, as before
            record = {"version": 1, "file": "xenogears.exe", "sources": "d1",
                      "sha256": hashlib.sha256(b"xenogears.exe").hexdigest()}
            self.assertEqual(seen["records"], {"original": record, "enhanced": record})  # the one executable, twice
            # the release's assets first, then the functions' names of both executables as linked
            tool = [sys.executable, "-I", "-B", release.ROOT / "tools/crash_symbols.py"]
            symbols, work = root / "cache/crash-symbols", ran.call_args_list[-2].args[-1].parent
            self.assertEqual([list(call.args) for call in ran.call_args_list[-2:]], [
                [*tool, "keep", "--version", tag, "--into", symbols, "--linux", work / "linux/both/xenogears",
                 "--windows", work / "unstripped.exe"],
                [*tool, "prune", symbols, "--keep", 25]])
            self.assertEqual(ran_before_promote, len(ran.call_args_list) - 2)
            names = promote.call_args.args[2]
            asset = "xenogears-pc-2026.11.0-link-tables.tar.gz"
            self.assertEqual(names[-2:], [asset, asset + ".sha256"])
            self.assertEqual(len(names), len(set(names)))
            # the Windows tables must record the .zip's own bytes, both sets the same ones, and the .zip must hold
            # the one executable with both schemas and no second executable
            for label, change, message in (
                    ("other bytes", dict(zip_bytes={exe: "other bytes"}), f"{exe} is not the bytes packaged in {top}.zip"),
                    ("two executables named", dict(installed_bytes={"enhanced": "xenogears-enhanced.exe"}),
                     "link tables name two executables .* both engines are in the one xenogears.exe"),
                    ("a second executable packaged", dict(zip_more=("xenogears-enhanced.exe",)),
                     f"{top}.zip holds xenogears-enhanced.exe: a release holds one executable with both engines"),
                    ("no Enhanced schema packaged", dict(zip_less=("xenogears-enhanced.xgschema",)),
                     f"{top}.zip holds no xenogears-enhanced.xgschema"),
                    ("no Enhanced tables", dict(no_tables=("enhanced",)), "wrote no link tables of the enhanced engine"),
                    ("no Original tables", dict(no_tables=("original",)), "wrote no link tables of the original engine")):
                self.zip_bytes, self.zip_more, self.zip_less, self.no_tables, self.installed_bytes = {}, (), (), (), {}
                for name, value in change.items():
                    setattr(self, name, value)
                seen.clear()
                with self.subTest(label), contextlib.ExitStack() as stack:
                    for cm in context():
                        stack.enter_context(cm)
                    promote = stack.enter_context(patch.object(release, "promote"))
                    with self.assertRaisesRegex(release.ReleaseError, message):
                        release.build(args, root / "cache", python, ubuntu, mingw, tag)
                    promote.assert_not_called()
                    self.assertNotIn("builds", seen)  # nothing gathered, nothing packed

    def test_names_that_could_not_be_kept_hold_no_release_back(self):
        for error in (subprocess.CalledProcessError(1, "crash_symbols.py"), OSError("no such file")):
            said = io.StringIO()
            with patch.object(release, "run", side_effect=error), contextlib.redirect_stderr(said):
                release.keep_crash_symbols(Path("cache"), "v2026.12.24.0", Path("xenogears"), Path("unstripped.exe"))
            self.assertIn("warning: the functions' names of v2026.12.24.0 were not kept", said.getvalue())

    FOUR_PART_CACHE = "XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n"
    US_SETS = (("original", "us", "original"), ("enhanced", "us", "enhanced"))
    JP_SETS = (("jp-original", "jp", "original"), ("jp-enhanced", "jp", "enhanced"))

    @staticmethod
    def link_tables_stand_in(*argv, **kwargs):
        """tools/link_tables.py as run() stands in for it (any other command does nothing): each build's sets, a
        four-part build's four, a build of both engines its two and a plain folder its one, under their region and
        configuration as config.txt names them, each with the record written beside it."""
        argv = [str(a) for a in argv]
        start = next((i for i, a in enumerate(argv) if a.endswith("tools/link_tables.py")), None)
        if start is None:
            return
        dest = Path(argv[-1])
        for build in map(Path, argv[start + 1:-2]):
            if release.four_part_build(build):
                folders = release.engine_folders(build, four_part=True).values()
            elif (build / release.ENHANCED / "link-tables").is_dir():
                folders = release.engine_folders(build).values()
            else:
                folders = [build]
            for folder in folders:
                region, config = (folder / "link-tables/config.txt").read_text().split()
                (dest / region / config).mkdir(parents=True, exist_ok=True)
                (dest / region / "asm-layout.json").write_text(f"{region} layout")
                (dest / region / config / "facts.json").write_text(f"{region} {config}")
                if (folder / "link-tables" / release.RECORD).is_file():
                    shutil.copy(folder / "link-tables" / release.RECORD, dest / region / config / release.RECORD)

    def windows_package(self, pending, tables, windows_sets):
        """The ZIP and --tables-out of build-windows-zip.sh, with the same executable in every record."""
        import zipfile
        top, exe = "xenogears-pc-2026.11.0-windows-x64", release.EXECUTABLE["windows"]
        made = hashlib.sha256(exe.encode()).hexdigest()
        japanese = self.JP_SCHEMAS if any(region == "jp" for _, region, _ in windows_sets) else ()
        with zipfile.ZipFile(pending / f"{top}.zip", "w") as packed:
            for name in (exe, *release.SCHEMAS["windows"], *japanese):
                packed.writestr(f"{top}/{name}", name)
        for key, region, engine in windows_sets:
            self.tables_of(tables / key, region, "windows", engine)
            (tables / key / "installed.sha256").write_text(made + "\n")

    def test_write_commands_for_one_or_both_discs(self):
        """Both write modes from the command line to the files installed, with the builders standing in."""
        for option in ("--write-tables", "--write-linux"):
            for regions in (("us",), ("jp",), ("us", "jp")):
                with self.subTest(option=option, regions=regions), tempfile.TemporaryDirectory() as temp:
                    self.check_write_command(Path(temp).resolve(), option, regions)

    def check_write_command(self, root: Path, option: str, regions: tuple[str, ...]):
        tables = option == "--write-tables"
        region, both = regions[0], len(regions) == 2
        cache, discs, dest = root / "cache", root / "player discs", root / "dest"
        python, ubuntu, mingw = root / "python", root / "ubuntu", root / "mingw"
        images = {v: discs / v / f"{v}.bin" for v in regions}
        options = ["--both-releases"] if both else []
        command = ["build-release.sh", "--discs", str(discs), option, str(dest), *options]
        if region == "jp":
            command += ["--region", "jp"]
        if not both:
            command += ["--cache", str(cache)]
            self.tools(python, ubuntu, mingw)

        def fetch(*args):
            # The default cache starts empty. Both images must have been found before filling it.
            self.assertEqual([c.args for c in find.call_args_list], [(release.ROOT, discs, v) for v in regions])
            self.tools(python, ubuntu, mingw)

        def install(folder, stage, platform):
            if tables:
                if both:
                    self.four_part_build(folder, platform)
                else:
                    self.both_build(folder, region, platform)
            if both:
                folder.mkdir(exist_ok=True)
                (folder / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
            extra = release.JP_SCHEMAS[platform] if both else ()
            self.installed(stage, platform, exe=platform, extra=extra)

        def linux(rootfs, tree, build, *argv, out=None):
            if out is None:
                install(build / f"{region}-both", build / f"{region}-stage", "linux")
            else:
                names = release.linux_release.release_names(argv[argv.index("--tag") + 1])
                (out / names["tarball"]).write_bytes(b"tarball")
                (out / names["sha256"]).write_text(f"{hashlib.sha256(b'tarball').hexdigest()}  {names['tarball']}\n")

        def windows(builder, work, cache, *argv):
            install(work / f"tree/build/pc/win-{region}-dist", work / "windows-stage", "windows")

        inputs, audits = release.release_inputs, []
        counts = {"us": 25, "jp": 24}
        count = sum(counts[v] for v in regions)
        what = "US and JP, both engines of both releases" if both else f"{region.upper()}, both engines"
        with patch.object(sys, "argv", command), patch.object(release, "DEFAULT_CACHE", cache), \
             patch.object(release, "python_pins", return_value=["pin"]), \
             patch.object(release, "cached_tools", return_value=(python, ubuntu, mingw)), \
             patch.object(inputs, "disc_image", side_effect=lambda r, d, v: images[v]) as find, \
             patch.object(release, "fetch", side_effect=fetch) as fetched, \
             patch.object(inputs, "copy_tree"), patch.object(inputs, "tree_digest", return_value="d1"), \
             patch.object(inputs, "module_count", side_effect=lambda tree, v: counts[v]), \
             patch.object(release.shutil, "which", return_value="bwrap"), \
             patch.object(release, "host_sandbox", wraps=release.host_sandbox) as sandbox, \
             patch.object(release, "run", side_effect=self.link_tables_stand_in) as ran, \
             patch.object(release, "builder", side_effect=linux) as builder, \
             patch.object(release, "windows_builder", side_effect=windows) as win, \
             patch.object(release.subprocess, "run", side_effect=self.audited(audits, count=count, what=what)), \
             contextlib.redirect_stdout(io.StringIO()) as said, contextlib.redirect_stderr(io.StringIO()) as err:
            self.assertEqual(release.main(), 0, err.getvalue())
        self.assertEqual([c.args for c in find.call_args_list], [(release.ROOT, discs, v) for v in regions])
        if both:
            fetched.assert_called_once_with(cache, ["pin"], python, ubuntu, mingw)
        else:
            fetched.assert_not_called()
        first = builder.call_args_list[0].args
        work, tag = first[1].parent, first[6]
        tree, build = work / "tree", work / ("tables" if tables else "linux")
        sandbox.assert_any_call(work, tree, python, *(image.parent for image in images.values()))
        deps = (sys.executable, "-I", "-B", release.ROOT / "tools/deps.py", "check", "--cache", cache)
        self.assertEqual([c.args for c in ran.call_args_list if c.args[0] != "bwrap"], [deps] if tables else [])
        prefix = (python / "bin/python3", "-E", "-s", "-B")
        commands = [c.args[c.args.index("--") + 1:] for c in ran.call_args_list if c.args[0] == "bwrap"]
        expected = [(*prefix, "tools/extract.py", v, "--image", image, "--check-image")
                    for v, image in images.items()]
        expected.append((*prefix, "tools/configure.py", *regions))
        if tables:
            expected.append((*prefix, tree / "tools/link_tables.py", build / f"{region}-both",
                             tree / f"build/pc/win-{region}-dist", "--dest", work / "link-tables"))
        self.assertEqual(commands, expected)
        self.assertEqual(first, (ubuntu, tree, build, "/bin/bash", "/work/source/packaging/build-linux-executables.sh",
                                 region, tag, *(["--write-tables"] if tables else []), *options))
        if tables:
            builder.assert_called_once()
            self.assertEqual(len(audits), 1)
            self.assertEqual(audits[0][audits[0].index("--exe"):], [
                "--exe", f"/work/build/{region}-stage/bin/xenogears", "--build", f"/work/build/{region}-both",
                "--ver", region, "--dist"])
            win.assert_called_once_with(mingw, work, cache, "bash", "/work/w/tree/tools/build_windows.sh",
                                        *(["--jp"] if region == "jp" else []), "--dist", "--release", tag[1:],
                                        "--write-tables", "--engine", "both", *options, "/work/w/windows-stage")
            self.assertEqual({p.name for p in dest.iterdir()}, set(regions))
            for v in regions:
                self.assertEqual((dest / v / "asm-layout.json").read_text(), f"{v} layout")
                for platform in ("linux", "windows"):
                    record = {"version": 1, "file": release.EXECUTABLE[platform], "sources": "d1",
                              "sha256": hashlib.sha256(platform.encode()).hexdigest()}
                    if both:
                        record["releases"] = ["us", "jp"]
                    for engine in ("original", "enhanced"):
                        config = f"{engine}-{platform}-x86_64"
                        folder = dest / v / config
                        self.assertEqual((folder / "facts.json").read_text(), f"{v} {config}")
                        self.assertEqual(json.loads((folder / release.RECORD).read_text()), record)
        else:
            win.assert_not_called()
            self.assertEqual(builder.call_count, 2)
            builder.assert_called_with(ubuntu, tree, build, "python3", "-I", "-B",
                                       "/work/source/packaging/linux_release.py", "package", "--tag", tag,
                                       "--stage", f"/work/build/{region}-stage", "--out-dir", "/work/out",
                                       "--ver", region, "--build", f"/work/build/{region}-both", out=work / "pending")
            names = release.linux_release.release_names(tag)
            self.assertEqual({p.name for p in dest.iterdir()}, {names["tarball"], names["sha256"]})
            what = "tarball for both releases (US and JP)" if both else f"{region} tarball"
            self.assertIn(f"Linux {what}: {count} checked module images", said.getvalue())

    def test_write_commands_refuse_the_wrong_number_of_parts_before_the_stage(self):
        for option, platform, requested in (("--write-tables", "Linux", True), ("--write-tables", "Windows", True),
                                            ("--write-linux", "Linux", True), ("--write-linux", "Linux", False)):
            with self.subTest(option=option, platform=platform, requested=requested), \
                 tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                dest = root / "dest"
                python, ubuntu, mingw = root / "python", root / "ubuntu", root / "mingw"
                self.tools(python, ubuntu, mingw)
                command = ["build-release.sh", "--discs", str(root / "discs"), "--cache", str(root / "cache"),
                           option, str(dest)]
                if requested:
                    command.append("--both-releases")

                def wrong_build(folder):
                    # No stage at all. Checking it before the cache would give the wrong error.
                    folder.mkdir(parents=True)
                    cache = "XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=OFF\n" if requested else self.FOUR_PART_CACHE
                    (folder / "CMakeCache.txt").write_text(cache)

                def linux(rootfs, tree, build, *argv):
                    if platform == "Linux":
                        wrong_build(build / "us-both")
                    else:
                        folder = self.four_part_build(build / "us-both", "linux")
                        (folder / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
                        self.installed(build / "us-stage", extra=release.JP_SCHEMAS["linux"])

                def windows(builder, work, cache, *argv):
                    wrong_build(work / "tree/build/pc/win-us-dist")

                inputs = release.release_inputs
                with patch.object(sys, "argv", command), patch.object(release, "python_pins", return_value=[]), \
                     patch.object(release, "cached_tools", return_value=(python, ubuntu, mingw)), \
                     patch.object(inputs, "disc_image", return_value=root / "disc.bin"), \
                     patch.object(inputs, "copy_tree"), patch.object(inputs, "module_count", return_value=25), \
                     patch.object(release.shutil, "which", return_value="bwrap"), patch.object(release, "run"), \
                     patch.object(release, "fetch") as fetch, \
                     patch.object(release, "builder", side_effect=linux) as built, \
                     patch.object(release, "windows_builder", side_effect=windows) as win, \
                     patch.object(release, "audit", return_value="payload ok"), \
                     patch.object(release, "staged_executable", wraps=release.staged_executable) as stage, \
                     patch.object(release, "install_tables") as install, patch.object(release, "promote") as promote, \
                     contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()) as err:
                    self.assertEqual(release.main(), 1)
                message = (f"--both-releases.*{platform}.*four parts" if requested
                           else "Linux.*four parts without --both-releases")
                self.assertRegex(err.getvalue(), message)
                built.assert_called_once()  # no packaging
                self.assertEqual(win.call_count, int(platform == "Windows"))
                self.assertEqual(stage.call_count, int(platform == "Windows"))  # only the good Linux stage
                for call in (fetch, install, promote):
                    call.assert_not_called()
                self.assertFalse(dest.exists())

    def test_release_commands_for_one_or_both_discs(self):
        """From the command line through both builders, the stages and the Linux, Steam Deck and Windows archives."""
        tag = "v2026.11.0"
        for both in (False, True):
            with self.subTest(both=both), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                cache, discs = root / "cache", root / "player discs"
                python, ubuntu, mingw = root / "python", root / "ubuntu", root / "mingw"
                self.tools(python, ubuntu, mingw)
                images = {"us": discs / "US Disc 1/us.bin"}
                if both:
                    images["jp"] = discs / "JP Disc 1/jp.bin"
                options = ["--both-releases"] if both else []
                command = ["build-release.sh", "--discs", str(discs), "--cache", str(cache), "--version", tag,
                           "--out", str(root / "out"), "--scratch", str(root), *options]

                def run(*argv, **kwargs):
                    if "--tables-out" in argv:
                        sets = self.US_SETS + self.JP_SETS if both else self.US_SETS
                        self.windows_package(argv[argv.index("--out") + 1], argv[argv.index("--tables-out") + 1], sets)
                    else:
                        self.link_tables_stand_in(*argv)

                def linux(builder, tree, build, *argv, out):
                    if both:
                        folder = self.four_part_build(build / "both", "linux")
                        (folder / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
                    else:
                        self.both_build(build / "both", "us", "linux")
                    extra = release.JP_SCHEMAS["linux"] if both else ()
                    self.installed(build / "us-stage", extra=extra)
                    stage = self.installed(build / "stage/usr", extra=extra)
                    files = {p.relative_to(stage).as_posix(): p.read_text() for p in stage.rglob("*") if p.is_file()}
                    self.archive_of(out / release.linux_release.release_names(tag)["tarball"], files)

                def deck(tag, tarball, libs, out):
                    return {"tarball": shutil.copyfile(tarball, out / "deck.tar.gz"), "program": []}

                counts = {"us": 25, "jp": 24}
                inputs = release.release_inputs
                with patch.object(sys, "argv", command), patch.object(release, "python_pins", return_value=[]), \
                     patch.object(release, "cached_tools", return_value=(python, ubuntu, mingw)), \
                     patch.object(inputs, "disc_image", side_effect=lambda r, d, ver: images[ver]) as find, \
                     patch.object(inputs, "copy_tree"), patch.object(inputs, "tree_digest", return_value="d1"), \
                     patch.object(inputs, "module_count", side_effect=lambda t, v: counts[v]), \
                     patch.object(release.shutil, "which", return_value="bwrap"), \
                     patch.object(release, "fetch") as fetch, \
                     patch.object(release, "host_sandbox", wraps=release.host_sandbox) as sandbox, \
                     patch.object(release, "run", side_effect=run) as ran, \
                     patch.object(release, "builder", side_effect=linux) as builder, \
                     patch.object(release.steamdeck_release, "package", side_effect=deck) as package, \
                     patch.object(release, "promote") as promote, contextlib.redirect_stdout(io.StringIO()) as said:
                    self.assertEqual(release.main(), 0)
                fetch.assert_not_called()
                package.assert_called_once()
                promote.assert_called_once()
                self.assertEqual([c.args for c in find.call_args_list], [(release.ROOT, discs, v) for v in images])
                pending = promote.call_args.args[0]
                work, tree = pending.parent, pending.parent / "tree"
                commands = [c.args[c.args.index("--") + 1:] for c in ran.call_args_list if c.args[0] == "bwrap"]
                self.assertEqual(commands[0], ("bash", tree / "packaging/build-windows-zip.sh", "--installer",
                                               "--makensis", str(ubuntu / "usr/bin/makensis"), "--discs", discs,
                                               "--cache", cache, "--version", tag, "--out", pending, "--scratch", work,
                                               "--builder", mingw, "--tables-out", work / "windows-tables",
                                               "--unstripped", work / release.UNSTRIPPED, *options))
                sandbox.assert_any_call(work, tree, python, *(image.parent for image in images.values()))
                prefix = (python / "bin/python3", "-E", "-s", "-B")
                splits = [(*prefix, "tools/extract.py", v, "--image", image, "--check-image")
                          for v, image in images.items()]
                self.assertEqual([c for c in commands if "tools/extract.py" in c or "tools/configure.py" in c],
                                 [*splits, (*prefix, "tools/configure.py", *images)])
                self.assertIn(f"Linux release: {49 if both else 25} checked module images", said.getvalue())
                builder.assert_called_once_with(ubuntu, tree, work / "linux", "/bin/bash",
                                                "/work/source/packaging/build-linux-release.sh", tag,
                                                "xenogears-pc_2026.11.0_amd64.deb", *options, out=pending)

    def release_with_tables(self, root: Path, windows_sets, linux_four_part: bool, *,
                            requested: bool | None = None) -> dict:
        """build() with the Windows builder's --tables-out holding windows_sets ((folder, region, engine), as
        packaging/build-windows-zip.sh writes them) and a Linux build of four parts or of one region; the real
        windows_table_sets, windows_tables and gather_tables (run() standing in for tools/link_tables.py). The link
        tables asset's files, or the ReleaseError raised."""
        python, ubuntu, mingw = root / "python", root / "ubuntu", root / "mingw"
        self.tools(python, ubuntu, mingw)
        tag = "v2026.11.0"
        asset = {}

        def windows(work, tree, cache, py, builder, mingw_, discs, tag_, pending, compiler, tables, both_releases):
            self.assertEqual(both_releases, args.both_releases)
            self.windows_package(pending, tables, windows_sets)

        def linux(work, tree, python_, ubuntu_, images, tag_, deb, pending, digest, both_releases):
            self.assertEqual(both_releases, args.both_releases)
            folder = work / "linux/both"
            if linux_four_part:
                self.four_part_build(folder, "linux")
                (folder / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
            else:
                self.both_build(folder, "us", "linux")
            for part in release.engine_folders(folder, linux_four_part).values():
                release.record(part, release.EXECUTABLE["linux"], "linux bytes", digest, four_part=linux_four_part)
            return folder

        def promote(pending, out, names):
            asset.update(self.archived(pending / release.tables_asset(tag)))

        args = argparse.Namespace(discs=root / "discs", out=root / "out", scratch=root, makensis=None,
                                  both_releases=linux_four_part if requested is None else requested)
        with patch.object(release.release_inputs, "disc_image", return_value=root / "d"), \
             patch.object(release.release_inputs, "copy_tree"), \
             patch.object(release.release_inputs, "tree_digest", return_value="d1"), \
             patch.object(release.shutil, "which", return_value="tool"), \
             patch.object(release, "run", side_effect=self.link_tables_stand_in), \
             patch.object(release, "build_windows", side_effect=windows), \
             patch.object(release, "build_linux", side_effect=linux), patch.object(release, "build_steamdeck"), \
             patch.object(release, "linux_tables", side_effect=AssertionError("second Linux build")), \
             patch.object(release, "promote", side_effect=promote), contextlib.redirect_stdout(io.StringIO()):
            release.build(args, root / "cache", python, ubuntu, mingw, tag)
        return asset

    def test_four_part_release_takes_the_japanese_windows_sets(self):
        """build(): a --tables-out of four sets (the US pair and jp-original/, jp-enhanced/, keyed as engine_folders
        keys them) from the Windows build around the four parts, with a Linux build of four parts, is recorded and
        gathered with four_part: the asset holds us/ and jp/, each with both engines of both platforms."""
        configs = {release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES}
        with tempfile.TemporaryDirectory() as temp:
            files = self.release_with_tables(Path(temp), self.US_SETS + self.JP_SETS, linux_four_part=True)
        for region in ("us", "jp"):
            self.assertEqual({name.split("/")[2] for name in files if name.count("/") == 3
                              and name.startswith(f"link-tables/{region}/")}, configs)
            for config in configs:
                self.assertEqual(files[f"link-tables/{region}/{config}/facts.json"], f"{region} {config}")
                self.assertIn(f"link-tables/{region}/{config}/{release.RECORD}", files)
                record = json.loads(files[f"link-tables/{region}/{config}/{release.RECORD}"])
                self.assertEqual(record["releases"], ["us", "jp"])
            for engine in release.ENGINES:  # the Windows sets recorded with the one executable, the .zip's bytes
                record = json.loads(files[f"link-tables/{region}/{engine}-windows-x86_64/{release.RECORD}"])
                self.assertEqual(record["sha256"], hashlib.sha256(b"xenogears.exe").hexdigest())
        self.assertEqual({name.split("/")[1] for name in files}, {"us", "jp"})

    def test_one_region_release_reads_its_two_windows_sets_as_before(self):
        """build(): a --tables-out of the two US sets with a one-region Linux build is gathered for us alone, as
        before; windows_table_sets reads exactly those two."""
        configs = {release.TABLES_CONFIG[p].format(engine=e) for p in release.PLATFORMS for e in release.ENGINES}
        with tempfile.TemporaryDirectory() as temp:
            files = self.release_with_tables(Path(temp), self.US_SETS, linux_four_part=False)
        self.assertEqual(set(files), {"link-tables/us/asm-layout.json",
                                      *(f"link-tables/us/{c}/{n}" for c in configs for n in ("facts.json", release.RECORD))})
        with tempfile.TemporaryDirectory() as temp:
            tables = Path(temp)
            for key, region, engine in self.US_SETS:
                self.tables_of(tables / key, region, "windows", engine)
                (tables / key / "installed.sha256").write_text("ab\n")
            self.assertEqual(release.windows_table_sets(tables),
                             ({"original": (tables / "original", "ab"), "enhanced": (tables / "enhanced", "ab")}, False))

    def test_windows_release_must_agree_with_the_option(self):
        """Even if the two builders agree with each other, the tables must agree with the option."""
        for requested, sets, message in (
                (True, self.US_SETS, "--both-releases.*Windows.*four parts"),
                (False, self.US_SETS + self.JP_SETS, "Windows.*four parts without --both-releases")):
            with self.subTest(requested=requested), tempfile.TemporaryDirectory() as temp, \
                 patch.object(release, "gather_tables", side_effect=AssertionError("gathered")), \
                 self.assertRaisesRegex(release.ReleaseError, message):
                self.release_with_tables(Path(temp), sets, linux_four_part=not requested, requested=requested)

    def test_four_part_tables_out_missing_a_japanese_set_is_refused(self):
        """build(): a --tables-out holding one Japanese set but not the other is refused, naming both, before
        anything is gathered or promoted; so is a Windows build of four parts beside a Linux build of one region,
        and a Linux build of four parts beside a Windows build of one."""
        for sets, linux_four, message in (
                (self.US_SETS + self.JP_SETS[:1], True, "hold jp-original but no jp-enhanced: an executable of both "
                                                        "releases links from all four sets"),
                (self.US_SETS + self.JP_SETS[1:], True, "hold jp-enhanced but no jp-original"),
                (self.US_SETS + self.JP_SETS, False, "only the Windows build holds both releases"),
                (self.US_SETS, True, "only the Linux build holds both releases")):
            with self.subTest(sets=[key for key, *_ in sets], linux=linux_four), tempfile.TemporaryDirectory() as temp:
                with patch.object(release, "gather_tables", side_effect=AssertionError("gathered")), \
                     self.assertRaisesRegex(release.ReleaseError, message):
                    self.release_with_tables(Path(temp), sets, linux_four_part=linux_four)
        with tempfile.TemporaryDirectory() as temp:  # a set without its executable's SHA-256
            tables = Path(temp)
            for key, region, engine in self.US_SETS + self.JP_SETS:
                self.tables_of(tables / key, region, "windows", engine)
                if key != "jp-enhanced":
                    (tables / key / "installed.sha256").write_text("ab\n")
            with self.assertRaisesRegex(release.ReleaseError, "no SHA-256 of its executable with the link tables of "
                                                              "the jp enhanced engine"):
                release.windows_table_sets(tables)

    def script_python(self) -> str:
        """The Python of packaging/build-windows-zip.sh (its PYLIB), as the script runs it."""
        text = (packaging / "build-windows-zip.sh").read_text()
        start = text.index("read -r -d '' PYLIB <<'PYEOF' || true\n")
        body = text[text.index("\n", start) + 1:]
        return body[:body.index("\nPYEOF\n")]

    def test_windows_zip_hands_on_the_sets_build_release_reads(self):
        """packaging/build-windows-zip.sh --tables-out: its table-sets (run here as the script runs it) gives the
        folders and the builds' folders build_release.py keys and reads, the US pair alone for a one-region build
        and the Japanese pair besides for the build around the four parts, read from the cache as four_part_build
        reads it; the copy step writes each set under that folder."""
        script = (packaging / "build-windows-zip.sh").read_text()
        self.assertIn('mapfile -t sets < <(py table-sets "$BUILD" "$REGION")', script)
        self.assertIn('cp -R "$from" "$TABLES_OUT/$key/link-tables"', script)
        self.assertIn('> "$TABLES_OUT/$key/installed.sha256"', script)
        code = self.script_python()
        for cache, four in ((None, False), ("XG_ENGINE:STRING=both\n", False),
                            ("XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=OFF\n", False),
                            ("XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=XG_BOTH_RELEASES-NOTFOUND\n", False),
                            ("XG_ENGINE:STRING=original\nXG_BOTH_RELEASES:BOOL=ON\n", False),
                            ("XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=ON\n", True),
                            ("XG_ENGINE:STRING=both\nXG_BOTH_RELEASES:BOOL=yes\n", True)):
            with self.subTest(cache=cache), tempfile.TemporaryDirectory() as temp:
                build = Path(temp)
                if cache is not None:
                    (build / "CMakeCache.txt").write_text(cache)
                self.assertIs(release.four_part_build(build), four)
                got = subprocess.run([sys.executable, "-I", "-B", "-c", code, str(packaging), "table-sets", str(build),
                                      "us"], capture_output=True, text=True, check=True).stdout.split("\n")[:-1]
                sets = [line.split(" ") for line in got]
                folders = release.engine_folders(build, four)
                self.assertEqual([key for key, *_ in sets], list(folders))
                self.assertEqual([key for key, *_ in sets], [key for key, *_ in release.table_parts("us", four)])
                for (key, inside, region, engine), (part, part_region, part_engine, _) in zip(
                        sets, release.table_parts("us", four)):
                    self.assertEqual((build / inside).resolve(), folders[key].resolve())
                    self.assertEqual((region, engine), (part_region, part_engine))
        with tempfile.TemporaryDirectory() as temp:  # one-region JP: its own pair; four parts are the US build's
            build = Path(temp)
            got = subprocess.run([sys.executable, "-I", "-B", "-c", code, str(packaging), "table-sets", str(build), "jp"],
                                 capture_output=True, text=True, check=True).stdout
            self.assertEqual(got, "original . jp original\nenhanced enhanced jp enhanced\n")
            (build / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
            refused = subprocess.run([sys.executable, "-I", "-B", "-c", code, str(packaging), "table-sets", str(build),
                                      "jp"], capture_output=True, text=True)
            self.assertEqual(refused.returncode, 1)
            self.assertIn("the build around the four parts is the US build", refused.stderr)

    def zip_lib(self, *args) -> subprocess.CompletedProcess:
        """One command of packaging/build-windows-zip.sh's Python, run as the script runs it."""
        return subprocess.run([sys.executable, "-I", "-B", "-c", self.script_python(), str(packaging),
                               *map(str, args)], capture_output=True, text=True)

    ONE_STAGE = ("xenogears.exe", "SDL3.dll", "COPYING.txt", "README.txt", "LICENSE-SDL3.txt", "LICENSE-imgui.txt",
                 "LICENSE-libchdr.txt", "LICENSE-rcheevos.txt", "LICENSE-Jukebox-font.txt", "LICENSE-glslang.txt",
                 "LICENSE-dav1d.txt", "xenogears.xgschema", "xenogears-enhanced.xgschema")
    JP_SCHEMAS = ("xenogears-jp.xgschema", "xenogears-enhanced-jp.xgschema")

    def test_windows_zip_stage_takes_the_japanese_schemas_from_a_four_part_build_only(self):
        """build-windows-zip.sh: parts says four for the US build around the four parts (and refuses one for jp),
        one otherwise; the stage check wants the Japanese release's two schemas from that build, and from any other
        build (or none named) exactly the files it always wanted; the script checks all four schemas then, and audits
        the game's executable against both discs' images (modules-both)."""
        script = (packaging / "build-windows-zip.sh").read_text()
        for line in ('PARTS="$(py parts "$BUILD" "$REGION")"', 'py stage "$STAGE" "$BUILD"',
                     'schemas+=(xenogears-jp.xgschema xenogears-enhanced-jp.xgschema)',
                     'GAME_COUNT="$(py modules-both "$TREE")"', 'for schema in "${schemas[@]}"; do',
                     'game) build="$BUILD"; name=xenogears.exe; count="$GAME_COUNT" ;;',
                     'sdl3) build="$TREE/tools/toolchain-src/sdl3-mingw/build"; name=SDL3.dll; count="$COUNT" ;;'):
            self.assertIn(line, script)
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            one, four = root / "one", root / "four"
            one.mkdir()
            four.mkdir()
            (one / "CMakeCache.txt").write_text("XG_ENGINE:STRING=both\n")
            (four / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
            self.assertEqual(self.zip_lib("parts", one, "us").stdout, "one\n")
            self.assertEqual(self.zip_lib("parts", one, "jp").stdout, "one\n")
            self.assertEqual(self.zip_lib("parts", four, "us").stdout, "four\n")
            refused = self.zip_lib("parts", four, "jp")
            self.assertEqual(refused.returncode, 1)
            self.assertIn("the build around the four parts is the US build", refused.stderr)
            for n, (build, files, error) in enumerate((
                    (one, self.ONE_STAGE, None),
                    (None, self.ONE_STAGE, None),
                    (four, self.ONE_STAGE + self.JP_SCHEMAS, None),
                    (one, self.ONE_STAGE + self.JP_SCHEMAS[:1], "stage: unexpected file xenogears-jp.xgschema"),
                    (None, self.ONE_STAGE + self.JP_SCHEMAS[1:], "stage: unexpected file xenogears-enhanced-jp.xgschema"),
                    (four, self.ONE_STAGE, "stage: no xenogears-enhanced-jp.xgschema, xenogears-jp.xgschema"),
                    (four, self.ONE_STAGE + self.JP_SCHEMAS[:1], "stage: no xenogears-enhanced-jp.xgschema "),
                    (four, self.ONE_STAGE[1:] + self.JP_SCHEMAS, "stage: no xenogears.exe "),
                    (four, self.ONE_STAGE + self.JP_SCHEMAS + ("xenogears-enhanced.exe",), "second executable"))):
                stage = root / f"stage{n}"
                stage.mkdir()
                for name in files:
                    (stage / name).write_text(name)
                with self.subTest(build=build and build.name, files=len(files), error=error):
                    got = self.zip_lib("stage", stage, *([build] if build else []))
                    if error is None:
                        self.assertEqual(got.returncode, 0, got.stderr)
                        self.assertEqual(sorted(line.split(" ")[1] for line in got.stdout.splitlines()), sorted(files))
                    else:
                        self.assertEqual(got.returncode, 1)
                        self.assertIn(error, got.stderr)

    def linked_build(self, build: Path, four: bool, without: str | None = None) -> Path:
        """A linked Windows build of both engines as build-windows-zip.sh's linked check reads it: caches, the
        executable, its map and part maps under their seal, the install's strip; with four the build around the
        four parts, the Japanese release's two builds inside it."""
        game = "CMAKE_BUILD_TYPE:STRING=Release\nXG_DIST:BOOL=ON\nXG_PE_TIMESTAMP:INTERNAL=1798588800\n"
        caches = {".": game + "XG_VERSION:STRING=US\nXG_ENGINE:STRING=both\n" + ("XG_BOTH_RELEASES:BOOL=ON\n" if four else ""),
                  "enhanced": game + "XG_VERSION:STRING=US\nXG_ENGINE:STRING=enhanced\nXG_ENGINE_PART:BOOL=ON\n"}
        if four:
            for inside, engine in (("jp", "original"), ("jp-enhanced", "enhanced")):
                caches[inside] = (game + f"XG_VERSION:STRING=JP\nXG_ENGINE:STRING={engine}\nXG_ENGINE_PART:BOOL=ON\n"
                                  "XG_BOTH_RELEASES:BOOL=ON\n")
        for inside, text in caches.items():
            (build / inside).mkdir(parents=True, exist_ok=True)
            (build / inside / "CMakeCache.txt").write_text(text)
        files = {"exe": "xenogears.exe", "map": "xenogears.exe.map"}
        parts = {"engine-original.o": "engine-original.o.map", "engine-enhanced.o": "enhanced/engine-enhanced.o.map"}
        if four:
            parts.update({"jp/engine-original.o": "jp/engine-original.o.map",
                          "jp-enhanced/engine-enhanced.o": "jp-enhanced/engine-enhanced.o.map"})
        if without:
            del parts[without]  # payload_pe.seal records only the maps that exist
        for rel in (*files.values(), *parts.values()):
            (build / rel).write_text(rel)
        digest = {rel: hashlib.sha256((build / rel).read_bytes()).hexdigest() for rel in (*files.values(), *parts.values())}
        (build / "xenogears.exe.payload.json").write_text(json.dumps(
            {"version": 1, **{key: digest[rel] for key, rel in files.items()},
             "parts": {key: digest[rel] for key, rel in parts.items()}}))
        (build / "cmake_install.cmake").write_text(
            'execute_process(COMMAND "/usr/bin/strip" "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/./xenogears.exe")\n')
        return build

    def test_windows_zip_linked_check_reads_the_japanese_builds_of_a_four_part_build(self):
        """build-windows-zip.sh linked: a build of one release is checked as before (its own build and enhanced/,
        and nothing else read); the build around the four parts besides needs jp/ and jp-enhanced/ to be the
        Japanese release's Original and Enhanced parts (XG_VERSION=JP, their engine, XG_ENGINE_PART, the same
        Release dist, XG_BOTH_RELEASES), and is the US build."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            for four in (False, True):
                with self.subTest(four=four):
                    got = self.zip_lib("linked", self.linked_build(root / f"good{four}", four), "game", "us")
                    self.assertEqual(got.returncode, 0, got.stderr)
                    sealed = json.loads(got.stdout)
                    self.assertEqual(sealed["strip"], ["env", "SOURCE_DATE_EPOCH=1798588800", "/usr/bin/strip"])
                    expected = {"engine-original.o", "engine-enhanced.o"}
                    if four:
                        expected.update({"jp/engine-original.o", "jp-enhanced/engine-enhanced.o"})
                    self.assertEqual(set(sealed["parts"]), expected)
            # one release: a jp/ folder in it is not read, as before
            build = self.linked_build(root / "one-with-jp", False)
            (build / "jp").mkdir()
            (build / "jp/CMakeCache.txt").write_text("XG_VERSION:STRING=US\n")
            self.assertEqual(self.zip_lib("linked", build, "game", "us").returncode, 0)

            def no_cache(build):
                (build / "jp-enhanced/CMakeCache.txt").unlink()

            def spoil(inside, old, new):
                def change(build):
                    text = (build / inside / "CMakeCache.txt").read_text()
                    (build / inside / "CMakeCache.txt").write_text(text.replace(old, new))
                return change

            for n, (change, region, error) in enumerate((
                    (no_cache, "us", "the Japanese release's enhanced engine (jp-enhanced/): no CMakeCache.txt"),
                    (spoil("jp", "XG_VERSION:STRING=JP", "XG_VERSION:STRING=US"), "us",
                     "the Japanese release's original engine (jp/): its build has XG_VERSION=US, not JP"),
                    (spoil("jp-enhanced", "XG_ENGINE:STRING=enhanced", "XG_ENGINE:STRING=original"), "us",
                     "(jp-enhanced/): its build has XG_ENGINE=original, not enhanced"),
                    (spoil("jp", "XG_ENGINE_PART:BOOL=ON", "XG_ENGINE_PART:BOOL=OFF"), "us",
                     "(jp/): its build has XG_ENGINE_PART=OFF, not ON"),
                    (spoil("jp", "XG_DIST:BOOL=ON", "XG_DIST:BOOL=OFF"), "us", "(jp/): its build has XG_DIST=OFF"),
                    (spoil("jp-enhanced", "XG_BOTH_RELEASES:BOOL=ON", "XG_BOTH_RELEASES:BOOL=OFF"), "us",
                     "(jp-enhanced/): its build is not a part of an executable of both releases"),
                    (None, "jp", "XG_VERSION=US, not JP"))):
                build = self.linked_build(root / f"bad{n}", True)
                if change:
                    change(build)
                with self.subTest(error=error):
                    got = self.zip_lib("linked", build, "game", region)
                    self.assertEqual(got.returncode, 1)
                    self.assertIn(error, got.stderr)

    def test_windows_zip_four_part_build_requires_both_japanese_part_maps(self):
        """Even a seal that agrees with every map present cannot stand in for a missing Japanese part map."""
        for part in ("jp/engine-original.o", "jp-enhanced/engine-enhanced.o"):
            with self.subTest(without=part), tempfile.TemporaryDirectory() as temp:
                build = self.linked_build(Path(temp), four=True, without=part)
                got = self.zip_lib("linked", build, "game", "us")
                self.assertEqual(got.returncode, 1)
                self.assertIn(f"game: no {part}.map in its build", got.stderr)

    def test_windows_zip_audit_reads_a_four_part_executable_as_both_releases(self):
        """build-windows-zip.sh audit: the game's executable of a build of one release must be read as both engines
        of that release, as before; from the build around the four parts as both engines of both releases, against
        the count given (both discs' images, modules-both). Each heading is refused for the other build."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            tree = root / "tree"
            (tree / "tools").mkdir(parents=True)
            (tree / "tools/payloadcheck.py").write_text(
                "import sys\nfrom pathlib import Path\n"
                "exe = sys.argv[sys.argv.index('--exe') + 1]\n"
                "held, count = (Path(__file__).parent / 'said.txt').read_text().split('|')\n"
                "print(f'retail module data in {exe} ({held}): {count} module images, runs of >= 16 bytes')\n"
                "print(\"payload ok: generated 0 runs/0 bytes, port 0/0, other 0/0; library 0/0; allowed 3/9, \"\n"
                "      \"symbol names 1/2, src (game C's own data) 0/0\")\n")
            one, four = root / "one", root / "four"
            for build, cache in ((one, "XG_ENGINE:STRING=both\n"), (four, self.FOUR_PART_CACHE)):
                build.mkdir()
                (build / "CMakeCache.txt").write_text(cache)
                (build / "xenogears.exe").write_text("exe")
            both = "US and JP, both engines of both releases"
            for build, said, count, error in (
                    (one, "US, both engines|25", 25, None),
                    (one, f"{both}|25", 25, "does not name this executable and region"),
                    (one, "US|25", 25, "did not read it as the executable with both engines"),
                    (four, f"{both}|49", 49, None),
                    (four, "US, both engines|49", 49, "does not name this executable and region"),
                    (four, "US and JP, both engines|49", 49, "does not name this executable and region"),
                    (four, f"{both}|25", 49, "the auditor read 25 module images (runs of 16), not all 49")):
                (tree / "tools/said.txt").write_text(said)
                with self.subTest(build=build.name, said=said):
                    got = self.zip_lib("audit", tree, build / "xenogears.exe", build, "us", count)
                    if error is None:
                        self.assertEqual(got.returncode, 0, got.stderr)
                        self.assertIn(f"exit 0, {count} module images", got.stdout)
                    else:
                        self.assertEqual(got.returncode, 1)
                        self.assertIn(error, got.stderr)

    def packed(self, root: Path, files: dict) -> Path:
        staged, pending = root / "staged", root / "pending"
        pending.mkdir(exist_ok=True)
        for rel, text in files.items():
            (staged / rel).parent.mkdir(parents=True, exist_ok=True)
            (staged / rel).write_text(text)
        release.pack_tables(staged, pending, "v2026.11.0")
        return pending / "xenogears-pc-2026.11.0-link-tables.tar.gz"

    def test_tables_asset_is_the_same_bytes_for_the_same_tables_and_unpacks_into_the_tree(self):
        files = {"us/asm-layout.json": "layout", "us/original-linux-x86_64/facts.json": "facts",
                 "us/original-linux-x86_64/srcdata/main.json": "plan"}
        with tempfile.TemporaryDirectory() as one, tempfile.TemporaryDirectory() as two:
            first = self.packed(Path(one), files)
            second = self.packed(Path(two), dict(reversed(files.items())))  # another order and other file times
            self.assertEqual(first.read_bytes(), second.read_bytes())
            self.assertEqual(first.with_name(first.name + ".sha256").read_text(),
                             f"{hashlib.sha256(first.read_bytes()).hexdigest()}  {first.name}\n")
            tree = Path(one) / "tree"
            (tree / "port/link-tables/us/stale-config").mkdir(parents=True)
            release.unpack_tables(first, tree)
            self.assertEqual({str(p.relative_to(tree / "port/link-tables")): p.read_text()
                              for p in (tree / "port/link-tables").rglob("*") if p.is_file()}, files)

    def test_tables_archive_with_anything_else_is_refused(self):
        import tarfile
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            cases = {"outside": ("elsewhere/file", tarfile.REGTYPE, ""), "above": ("link-tables/../x", tarfile.REGTYPE, ""),
                     "link": ("link-tables/us", tarfile.SYMTYPE, "/etc"), "hard": ("link-tables/a", tarfile.LNKTYPE, "b")}
            for label, (name, kind, target) in cases.items():
                with self.subTest(label):
                    asset = root / f"{label}.tar.gz"
                    with tarfile.open(asset, "w:gz") as archive:
                        info = tarfile.TarInfo(name)
                        info.type, info.linkname = kind, target
                        archive.addfile(info, io.BytesIO(b"") if kind == tarfile.REGTYPE else None)
                    tree = root / label
                    (tree / "port/link-tables").mkdir(parents=True)
                    (tree / "port/link-tables/keep").write_text("kept")
                    with self.assertRaisesRegex(release.ReleaseError, "not a file or folder under link-tables"):
                        release.unpack_tables(asset, tree)
                    self.assertEqual((tree / "port/link-tables/keep").read_text(), "kept")
            (root / "junk").write_text("not an archive")
            with self.assertRaisesRegex(release.ReleaseError, "not a link tables archive"):
                release.unpack_tables(root / "junk", root / "tree")

    def test_same_sources_must_give_the_recorded_executable(self):
        """compare(): the one executable against the record with each engine's tables, since it links from both."""
        with tempfile.TemporaryDirectory() as temp:
            stage, tables = self.stage(Path(temp), "d1")
            made = self.made(stage)
            lines = release.compare(made, tables, "d1", True, "not reproduced")
            self.assertEqual(lines, [f"bin/xenogears {made}: the bytes of the disc-backed build the {engine} engine's "
                                     "tables were made with (payload audit passed there)" for engine in release.ENGINES])
            # one engine's tables recording other bytes is the executable not reproduced, whatever the other says
            record = tables / "enhanced-linux-x86_64" / release.RECORD
            kept = json.loads(record.read_text())
            record.write_text(json.dumps({**kept, "sha256": "0" * 64}))
            with self.assertRaisesRegex(release.ReleaseError, f"bin/xenogears is {made}, but the enhanced engine's tables "
                                                              f"record {'0' * 64} for these same sources: not reproduced$"):
                release.compare(made, tables, "d1", False, "not reproduced")
            # tables that record an executable of the Enhanced engine alone are not this executable's
            record.write_text(json.dumps({**kept, "file": "bin/xenogears-enhanced"}))
            with self.assertRaisesRegex(release.ReleaseError, "the enhanced engine's tables record bin/xenogears-enhanced "
                                                              "for these same sources, not bin/xenogears$"):
                release.compare(made, tables, "d1", False, "not reproduced")
            record.write_text(json.dumps(kept))
            (stage / "bin/xenogears").write_text("another compiler's")
            with self.assertRaisesRegex(release.ReleaseError, "bin/xenogears is .* the original engine's tables record "
                                                              ".* not reproduced; bin/xenogears is .* the enhanced "
                                                              "engine's tables record .* not reproduced$"):
                release.compare(self.made(stage), tables, "d1", False, "not reproduced")

    @staticmethod
    def free_tables(tables: Path, regions=("us", "jp"), four_part=True):
        """The layouts and records seen by a checkout or by a build from the tables archive."""
        for region in regions:
            (tables / region).mkdir(parents=True)
            (tables / region / "asm-layout.json").write_text("{}")
            for platform, name in (("linux", "bin/xenogears"), ("windows", "xenogears.exe")):
                record = {"version": 1, "file": name, "sources": "d1",
                          "sha256": hashlib.sha256(platform.encode()).hexdigest()}
                if four_part:
                    record["releases"] = ["us", "jp"]
                for engine in ("original", "enhanced"):
                    config = tables / region / f"{engine}-{platform}-x86_64"
                    config.mkdir()
                    (config / "facts.json").write_text("{}")
                    (config / "executable.json").write_text(json.dumps(record))

    def test_compare_checks_every_part_of_both_releases(self):
        with tempfile.TemporaryDirectory() as temp:
            tables = Path(temp)
            self.free_tables(tables)
            for platform in ("linux", "windows"):
                with self.subTest(platform=platform):
                    made = hashlib.sha256(platform.encode()).hexdigest()
                    args = made, tables / "us", "d1"
                    lines = release.compare(*args, True, "not reproduced", platform, four_part=True)
                    self.assertEqual(len(lines), 4)
                    for label, line in zip(("original", "enhanced", "jp original", "jp enhanced"), lines):
                        self.assertIn(f"the {label} engine's tables were made with (payload audit passed there)", line)
                    record = tables / "jp" / f"enhanced-{platform}-x86_64/executable.json"
                    record.write_text(json.dumps({**json.loads(record.read_text()), "sha256": "other"}))
                    for reproduce in (False, True):
                        with self.assertRaisesRegex(release.ReleaseError, "jp enhanced engine's tables record other"):
                            release.compare(*args, reproduce, "not reproduced", platform, four_part=True)

    def test_different_releases_are_not_compared(self):
        for four_part, held in ((False, "both releases"), (True, "one release")):
            with self.subTest(held=held), tempfile.TemporaryDirectory() as temp:
                tables = Path(temp)
                self.free_tables(tables, four_part=not four_part)
                args = "other bytes", tables / "us", "d1"
                message = f"nothing to compare (the tables record an executable of {held})"
                lines = release.compare(*args, False, "", four_part=four_part)
                self.assertEqual(len(lines), 4 if four_part else 2)
                self.assertTrue(all(message in line for line in lines))
                with self.assertRaisesRegex(release.ReleaseError, "--reproduce") as failure:
                    release.compare(*args, True, "", four_part=four_part)
                self.assertIn(message, str(failure.exception))

    def test_malformed_releases_cannot_reproduce_even_identical_bytes(self):
        for four_part in (False, True):
            with tempfile.TemporaryDirectory() as temp:
                tables = Path(temp)
                self.free_tables(tables, four_part=four_part)
                path = tables / "us/original-linux-x86_64/executable.json"
                record = json.loads(path.read_text())
                args = record["sha256"], tables / "us", "d1"
                for value in (None, 1, "us", {}, [], ["us"], ["jp", "us"], ["us", {}]):
                    with self.subTest(four_part=four_part, value=value):
                        path.write_text(json.dumps({**record, "releases": value}))
                        lines = release.compare(*args, False, "", four_part=four_part)
                        self.assertIn("nothing to compare", lines[0])
                        with self.assertRaisesRegex(release.ReleaseError, "--reproduce.*original engine"):
                            release.compare(*args, True, "", four_part=four_part)

    def test_other_sources_are_not_compared(self):
        with tempfile.TemporaryDirectory() as temp:
            stage, tables = self.stage(Path(temp), "d1")
            lines = release.compare(self.made(stage), tables, "d2", False, "")
            self.assertEqual(len(lines), 2)
            self.assertTrue(all("an executable of other sources" in line for line in lines))
            with self.assertRaisesRegex(release.ReleaseError, "--reproduce: the original engine's tables record no "
                                                              "bin/xenogears built from these sources; --reproduce: the "
                                                              "enhanced engine's tables record no bin/xenogears"):
                release.compare(self.made(stage), tables, "d2", True, "")
            # one engine's tables of these sources and the other's of others: --reproduce wants both
            record = tables / "original-linux-x86_64" / release.RECORD
            record.write_text(json.dumps({**json.loads(record.read_text()), "sources": "d2"}))
            lines = release.compare(self.made(stage), tables, "d2", False, "")
            self.assertIn("the original engine's tables were made with", lines[0])
            self.assertIn("nothing to compare (the enhanced engine's tables record an executable of other sources)", lines[1])
            with self.assertRaisesRegex(release.ReleaseError, "^--reproduce: the enhanced engine's tables record no "
                                                              "bin/xenogears built from these sources$"):
                release.compare(self.made(stage), tables, "d2", True, "")
        with tempfile.TemporaryDirectory() as temp:
            stage, tables = self.stage(Path(temp), "d1", record=False)
            lines = release.compare(self.made(stage), tables, "d1", False, "")
            self.assertEqual(len(lines), 2)
            self.assertTrue(all("no executable" in line for line in lines))
            (stage / "bin/xenogears").unlink()
            with self.assertRaisesRegex(release.ReleaseError, "left no bin/xenogears"):
                release.staged_executable(stage)

    def test_tables_replace_their_configurations_only(self):
        with tempfile.TemporaryDirectory() as temp:
            staged, dest = Path(temp) / "staged", Path(temp) / "checkout/port/link-tables"
            for path, text in (("us/asm-layout.json", "new"), ("us/original-linux-x86_64/facts.json", "new"),
                               ("us/original-linux-x86_64/srcdata/main.json", "new")):
                (staged / path).parent.mkdir(parents=True, exist_ok=True)
                (staged / path).write_text(text)
            for path in ("us/asm-layout.json", "us/original-linux-x86_64/srcdata/gone.json",
                         "us/original-windows-x86_64/facts.json", "jp/asm-layout.json"):
                (dest / path).parent.mkdir(parents=True, exist_ok=True)
                (dest / path).write_text("old")
            with contextlib.redirect_stdout(io.StringIO()):
                release.install_tables(staged, dest)
            self.assertEqual({str(p.relative_to(dest)): p.read_text() for p in dest.rglob("*") if p.is_file()}, {
                "us/asm-layout.json": "new", "us/original-linux-x86_64/facts.json": "new",
                "us/original-linux-x86_64/srcdata/main.json": "new", "us/original-windows-x86_64/facts.json": "old",
                "jp/asm-layout.json": "old"})

    @staticmethod
    def table_installation(root: Path, installed: bool = True):
        staged, dest = root / "staged", root / "checkout/port/link-tables"
        replacements = ("us/asm-layout.json", "us/enhanced/facts.json", "us/original/facts.json")
        for name in replacements:
            (staged / name).parent.mkdir(parents=True, exist_ok=True)
            (staged / name).write_text(f"new {name}")
        if installed:
            for name in (*replacements, "us/enhanced/stale.json", "us/other/facts.json", "jp/asm-layout.json"):
                (dest / name).parent.mkdir(parents=True, exist_ok=True)
                (dest / name).write_text(f"old {name}")
        return staged, dest

    @staticmethod
    def table_tree(folder: Path) -> dict:
        return {str(path.relative_to(folder)): None if path.is_dir() else path.read_bytes()
                for path in folder.rglob("*")}

    def test_tables_copy_failure_leaves_the_installed_set_intact(self):
        copyfile = shutil.copyfile
        for name, installed in (("us/asm-layout.json", True), ("us/enhanced/facts.json", True),
                                ("us/original/facts.json", True), ("us/original/facts.json", False)):
            with self.subTest(name=name, installed=installed), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                staged, dest = self.table_installation(root, installed)
                before = self.table_tree(root)

                def partial_copy(src, dst, **kwargs):
                    if Path(src) == staged / name:
                        Path(dst).write_bytes(Path(src).read_bytes()[:3])
                        raise OSError(errno.ENOSPC, "disk full")
                    return copyfile(src, dst, **kwargs)

                with patch.object(shutil, "copyfile", partial_copy), contextlib.redirect_stdout(io.StringIO()) as said, \
                     self.assertRaisesRegex(OSError, "disk full"):
                    release.install_tables(staged, dest)
                self.assertEqual(self.table_tree(root), before)
                self.assertEqual(said.getvalue(), "")

    def test_tables_rename_failure_restores_the_previous_set(self):
        replace = release.os.replace
        for installed in (True, False):
            with self.subTest(installed=installed), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                staged, dest = self.table_installation(root, installed)
                (staged / "jp").mkdir()
                (staged / "jp/asm-layout.json").write_text("new jp")
                before = self.table_tree(root)
                failure = OSError(errno.EIO, "rename failed")

                def fail_rename(src, dst):
                    if dst == dest / "us/original" and (src / "facts.json").read_text().startswith("new"):
                        self.assertEqual((dest / "jp/asm-layout.json").read_text(), "new jp")
                        self.assertEqual((dest / "us/enhanced/facts.json").read_text(), "new us/enhanced/facts.json")
                        raise failure
                    return replace(src, dst)

                with patch.object(release.os, "replace", fail_rename), contextlib.redirect_stdout(io.StringIO()) as said, \
                     self.assertRaises(OSError) as caught:
                    release.install_tables(staged, dest)
                self.assertIs(caught.exception, failure)
                self.assertEqual(self.table_tree(root), before)
                self.assertEqual(said.getvalue(), "")

    def test_tables_failed_restore_identifies_the_saved_configuration(self):
        with tempfile.TemporaryDirectory() as temp:
            staged, dest = self.table_installation(Path(temp))
            before = self.table_tree(dest / "us")
            replace = release.os.replace
            failure = OSError(errno.EIO, "rename failed")
            saved = None

            def fail_rename(src, dst):
                nonlocal saved
                if dst == dest / "us/original" and (src / "facts.json").read_text().startswith("new"):
                    raise failure
                if dst == dest / "us/enhanced" and (src / "stale.json").exists():
                    saved = src
                    raise OSError(errno.EACCES, "restore failed")
                return replace(src, dst)

            with patch.object(release.os, "replace", fail_rename), contextlib.redirect_stdout(io.StringIO()) as said, \
                 self.assertRaises(OSError) as caught:
                release.install_tables(staged, dest)
            self.assertIs(caught.exception, failure)
            self.assertEqual(said.getvalue(), "")
            self.assertIsNotNone(saved)
            self.assertIn(str(saved), str(caught.exception))
            self.assertIn("restore failed", str(caught.exception))
            # The saved directory is all that is needed to finish restoring the region.
            saved.rename(dest / "us/enhanced")
            self.assertEqual(self.table_tree(dest / "us"), before)

    def test_tables_install_keeps_modes_and_prints_only_installed_paths(self):
        for installed in (True, False):
            with self.subTest(installed=installed), tempfile.TemporaryDirectory() as temp:
                staged, dest = self.table_installation(Path(temp), installed)
                if installed:
                    (dest / "us/asm-layout.json").chmod(0o640)
                (staged / "us/enhanced").chmod(0o751)
                (staged / "us/enhanced/facts.json").chmod(0o644)
                expected = self.table_tree(dest)
                expected.pop("us/enhanced/stale.json", None)
                expected.update(self.table_tree(staged))
                with contextlib.redirect_stdout(io.StringIO()) as said:
                    release.install_tables(staged, dest)
                self.assertEqual(self.table_tree(dest), expected)
                targets = [dest / "us" / name for name in ("asm-layout.json", "enhanced", "original")]
                self.assertEqual(said.getvalue().splitlines(), [str(path) for path in targets])
                for name in (".", "us", "us/asm-layout.json", "us/enhanced", "us/enhanced/facts.json"):
                    mode = stat.S_IMODE((staged / name).stat().st_mode)
                    if installed and name == "us/asm-layout.json":
                        mode = 0o640
                    self.assertEqual(stat.S_IMODE((dest / name).stat().st_mode), mode, name)

    def test_without_discs_refuses_a_checkout_without_tables(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            args = argparse.Namespace(out=root / "out", scratch=root, region="us", reproduce=False, tables=None,
                                      only=None)
            with patch.object(release, "ROOT", root / "checkout"), patch.object(release, "builder") as builder:
                with self.assertRaisesRegex(release.ReleaseError, "no link tables for us .*link-tables.tar.gz"):
                    release.build_free(args, root / "cache", root / "ubuntu", root / "mingw", "v2026.11.0")
                args.tables = root / "absent.tar.gz"
                with self.assertRaisesRegex(release.ReleaseError, "no such file"):
                    release.build_free(args, root / "cache", root / "ubuntu", root / "mingw", "v2026.11.0")
            builder.assert_not_called()
            self.assertFalse((root / "out").exists())

    def test_disc_free_build_selects_releases_from_the_layouts(self):
        for archive in (False, True):
            for regions, requested in ((("us",), None), (("us", "jp"), None),
                                       (("us", "jp"), "us"), (("us", "jp"), "jp")):
                with self.subTest(archive=archive, regions=regions, requested=requested), \
                     tempfile.TemporaryDirectory() as temp:
                    self.check_disc_free_command(Path(temp), archive, regions, requested)

    def check_disc_free_command(self, root, archive, regions, requested):
        tag, region = "v2026.11.0", requested or "us"
        both = len(regions) == 2 and requested is None
        options = ["--both-releases"] if both else []
        checkout, out = root / "checkout", root / "out"
        checkout.mkdir()
        cache, ubuntu, mingw = root / "cache", root / "ubuntu", root / "mingw"
        self.tools(root / "python", ubuntu, mingw)
        command = ["build-release.sh", "--cache", str(cache), "--version", tag, "--out", str(out)]
        local = checkout / "port/link-tables"
        if archive:
            # The archive decides even when the checkout has the other layouts.
            self.free_tables(local, ("us",) if len(regions) == 2 else ("us", "jp"))
            self.free_tables(root / "tables", regions, four_part=len(regions) == 2)
            release.pack_tables(root / "tables", root, tag)
            command += ["--tables", str(root / release.tables_asset(tag))]
        else:
            self.free_tables(local, regions, four_part=len(regions) == 2)
        command += ["--region", requested] if requested else ["--reproduce"]

        def linux(builder, tree, build, *argv, **kwargs):
            if argv[0] == "/bin/bash":
                self.assertEqual(argv, ("/bin/bash", "/work/source/packaging/build-linux-executables.sh",
                                        region, tag, *options))
                self.installed(build / f"{region}-stage", exe="linux", extra=release.JP_SCHEMAS["linux"] if both else ())

        def windows(builder, work, cache, *argv):
            self.assertEqual(argv, ("bash", "/work/w/tree/tools/build_windows.sh", *(["--jp"] if region == "jp" else []),
                                    "--dist", "--release", tag[1:], "--no-audit", "--engine", "both", *options,
                                    "/work/w/windows-stage"))
            if both:
                folder = work / "tree/build/pc/win-us-dist"
                folder.mkdir(parents=True)
                (folder / "CMakeCache.txt").write_text(self.FOUR_PART_CACHE)
            self.installed(work / "windows-stage", "windows", exe="windows", extra=self.JP_SCHEMAS if both else ())

        with patch.object(sys, "argv", command), patch.object(release, "ROOT", checkout), \
             patch.object(release, "python_pins", return_value=[]), patch.object(release, "run"), \
             patch.object(release, "cached_tools", return_value=(root / "python", ubuntu, mingw)), \
             patch.object(release.shutil, "which", return_value="bwrap"), \
             patch.object(release.release_inputs, "tree_digest", return_value="d1"), \
             patch.object(release, "builder", side_effect=linux), \
             patch.object(release, "windows_builder", side_effect=windows), \
             contextlib.redirect_stdout(io.StringIO()) as said, contextlib.redirect_stderr(io.StringIO()) as errors:
            self.assertEqual(release.main(), 0, errors.getvalue())
        if requested:
            self.assertEqual(said.getvalue().count("nothing to compare (the tables record an executable of both releases)"), 4)
        else:
            self.assertEqual(said.getvalue().count("(payload audit passed there)"), 8 if both else 4)
        prefix = "xenogears-pc-2026.11.0"
        sums = f"{prefix}-executables.sha256" if both else f"{prefix}-{region}-executables.sha256"
        self.assertEqual({p.name for p in out.iterdir()}, {sums, f"{prefix}-linux-x86_64", f"{prefix}-windows-x64"})
        self.assertEqual((out / sums).read_text(),
                         f"{hashlib.sha256(b'linux').hexdigest()}  {prefix}-linux-x86_64/bin/xenogears\n"
                         f"{hashlib.sha256(b'windows').hexdigest()}  {prefix}-windows-x64/xenogears.exe\n")

    def test_disc_free_archive_is_inspected_before_output_check_but_not_unpacked(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            asset = self.packed(root, {"us/asm-layout.json": "{}", "jp/asm-layout.json": "{}"})
            out = root / "out"
            out.mkdir()
            (out / "xenogears-pc-2026.11.0-executables.sha256").touch()
            args = argparse.Namespace(out=out, scratch=root, region=None, reproduce=False, tables=asset, only="linux")
            with patch.object(release.tarfile.TarFile, "extractall") as extract:
                with self.assertRaisesRegex(release.ReleaseError, "already holds xenogears-pc-2026.11.0-executables"):
                    release.build_free(args, root / "cache", root / "ubuntu", root / "mingw", "v2026.11.0")
                asset.write_text("not an archive")
                with self.assertRaisesRegex(release.ReleaseError, "--tables .*not a link tables archive"):
                    release.build_free(args, root / "cache", root / "ubuntu", root / "mingw", "v2026.11.0")
                extract.assert_not_called()

    def test_disc_free_windows_needs_both_japanese_sets_before_building(self):
        for engine in ("original", "enhanced"):
            with self.subTest(engine=engine), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                checkout = root / "checkout"
                self.tools(root / "python", root / "ubuntu", root / "mingw")
                self.free_tables(checkout / "port/link-tables")
                missing = f"{engine}-windows-x86_64/facts.json"
                (checkout / "port/link-tables/jp" / missing).unlink()
                args = argparse.Namespace(out=root / "out", scratch=root, region=None, reproduce=False,
                                          tables=None, only="windows")
                with patch.object(release, "ROOT", checkout), patch.object(release, "run"), \
                     patch.object(release.shutil, "which", return_value="bwrap"), \
                     patch.object(release, "windows_executable") as windows, \
                     contextlib.redirect_stdout(io.StringIO()), \
                     self.assertRaisesRegex(release.ReleaseError, f"no Windows tables for jp .*{missing}"):
                    release.build_free(args, root / "cache", root / "ubuntu", root / "mingw", "v2026.11.0")
                windows.assert_not_called()
                self.assertFalse(args.out.exists())

    def test_without_discs_writes_the_folder_and_its_sums(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            checkout, ubuntu, out = root / "checkout", root / "ubuntu", root / "out"
            (checkout / "port/link-tables/us").mkdir(parents=True)
            (checkout / "port/link-tables/us/asm-layout.json").write_text("{}")
            (ubuntu / "usr/bin").mkdir(parents=True)
            (ubuntu / "usr/bin/makensis").touch()
            calls = []

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                calls.append((command[-2:] if "bash" in command[0] else command[-1:], writable))
                if "bash" in command[0]:
                    stage = build / "us-stage"
                    self.installed(stage, extra=self.extra)
                    stage.chmod(0o751)
                    executable = stage / "bin/xenogears"
                    executable.chmod(executable.stat().st_mode | stat.S_IXUSR)

            self.extra = ("bin/xenogears-enhanced",)  # a build that still makes a second executable: nothing written
            args = argparse.Namespace(out=out, scratch=root, region="us", reproduce=False, tables=None, only="linux")
            with patch.object(release, "ROOT", checkout), patch.object(release, "builder", side_effect=builder), \
                 patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(release.ReleaseError, "the builder left bin/xenogears-enhanced"):
                    release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
            self.assertFalse(out.exists())
            self.extra = ()
            calls.clear()
            with patch.object(release, "ROOT", checkout), patch.object(release, "builder", side_effect=builder), \
                 patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
                with self.assertRaisesRegex(release.ReleaseError, "already holds"):
                    release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
            self.assertEqual(calls, [(("/work/source/tools/pc_sources.py",), True), (("us", "v2026.11.0"), False)])
            # a release's tables in place of the checkout's: the build links from what the archive holds
            shutil.rmtree(checkout / "port/link-tables")
            asset = self.packed(root, {"us/asm-layout.json": "from the release"})
            linked = []

            def with_tables(rootfs, tree, build, *command, out=None, writable=False):
                linked.append((tree / "port/link-tables/us/asm-layout.json").read_text())
                builder(rootfs, tree, build, *command, out=out, writable=writable)

            args = argparse.Namespace(out=root / "out2", scratch=root, region="us", reproduce=False, tables=asset,
                                      only="linux")
            with patch.object(release, "ROOT", checkout), patch.object(release, "builder", side_effect=with_tables), \
                 patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
                args = argparse.Namespace(out=root / "out3", scratch=root, region="jp", reproduce=False, tables=asset,
                                          only="linux")
                with self.assertRaisesRegex(release.ReleaseError, "holds no tables for jp"):
                    release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
            self.assertEqual(linked, ["from the release", "from the release"])
            self.assertFalse((checkout / "port/link-tables").exists())  # the checkout itself is not written to
            folder, sums = "xenogears-pc-2026.11.0-linux-x86_64", "xenogears-pc-2026.11.0-us-executables.sha256"
            self.assertEqual(sorted(p.name for p in out.iterdir()), [folder, sums])
            # one executable, and the folder holds it with each engine's state schema
            self.assertEqual((out / sums).read_text(),
                             f"{hashlib.sha256(b'one executable').hexdigest()}  {folder}/bin/xenogears\n")
            self.assertEqual(stat.S_IMODE((out / folder).stat().st_mode), 0o751)
            self.assertTrue((out / folder / "bin/xenogears").stat().st_mode & stat.S_IXUSR)
            self.assertEqual(sorted(str(p.relative_to(out / folder)) for p in (out / folder).rglob("*") if p.is_file()),
                             sorted(["bin/xenogears", *release.SCHEMAS["linux"]]))
            self.assertFalse(list(root.glob(".xenogears-release-*")))

    def failed_free_build(self, root: Path) -> OSError:
        checkout, ubuntu, mingw = root / "checkout", root / "ubuntu", root / "mingw"
        self.tools(root / "python", ubuntu, mingw)
        tables = checkout / "port/link-tables/us"
        for engine in release.ENGINES:
            config = tables / release.TABLES_CONFIG["windows"].format(engine=engine)
            config.mkdir(parents=True)
            (config / "facts.json").write_text("{}")
        (tables / "asm-layout.json").write_text("{}")

        def builder(rootfs, tree, build, *command, **kwargs):
            if "bash" in command[0]:
                self.installed(build / "us-stage")

        def windows(work, *args, **kwargs):
            return self.installed(work / "windows-stage", "windows")

        args = argparse.Namespace(out=root / "out", scratch=root, region="us", reproduce=False, tables=None, only=None)
        with patch.object(release, "ROOT", checkout), patch.object(release, "run"), \
             patch.object(release, "builder", side_effect=builder), \
             patch.object(release, "windows_executable", side_effect=windows), \
             patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()), \
             self.assertRaises(release.ReleaseError) as caught:
            release.build_free(args, root / "cache", ubuntu, mingw, "v2026.11.0")
        cause = caught.exception.__cause__
        self.assertIsInstance(cause, OSError)
        self.assertEqual(str(caught.exception), f"writing into --out {args.out}: {cause}")
        self.assertFalse(list(root.glob(".xenogears-release-*")))
        return cause

    def test_without_discs_late_folder_collision(self):
        mkdir = release.os.mkdir
        for platform in release.PLATFORMS:
            with self.subTest(platform=platform), tempfile.TemporaryDirectory() as temp:
                root = Path(temp)
                out = root / "out"
                linux = out / release.linux_release.release_names("v2026.11.0")["folder"]
                windows = out / release.windows_release.release_names("v2026.11.0")["folder"]
                folder = linux if platform == "linux" else windows
                other = folder / "other"

                def competing_mkdir(path, *args, **kwargs):
                    if Path(path) == folder:
                        if platform == "windows":
                            self.assertEqual((linux / "bin/xenogears").read_bytes(), b"one executable")
                        mkdir(folder)
                        other.write_bytes(b"competing build")
                    return mkdir(path, *args, **kwargs)

                with patch.object(release.os, "mkdir", competing_mkdir):
                    self.assertIsInstance(self.failed_free_build(root), FileExistsError)
                self.assertEqual(list(out.iterdir()), [folder])
                self.assertEqual(list(folder.iterdir()), [other])
                self.assertEqual(other.read_bytes(), b"competing build")

    def test_without_discs_late_checksum_collision(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "out"
            sums = out / "xenogears-pc-2026.11.0-us-executables.sha256"
            open_file = Path.open

            def competing_open(path, *args, **kwargs):
                if path == sums:
                    windows = out / release.windows_release.release_names("v2026.11.0")["folder"]
                    self.assertEqual((windows / "xenogears.exe").read_bytes(), b"one executable")
                    with open_file(path, "xb") as other:
                        other.write(b"competing checksum\n")
                return open_file(path, *args, **kwargs)

            with patch.object(Path, "open", competing_open):
                self.assertIsInstance(self.failed_free_build(root), FileExistsError)
            self.assertEqual(list(out.iterdir()), [sums])
            self.assertEqual(sums.read_bytes(), b"competing checksum\n")

    def test_without_discs_removes_partial_copy(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "out"
            windows = out / release.windows_release.release_names("v2026.11.0")["folder"]
            copyfile = shutil.copyfile

            def partial_copy(src, dst, **kwargs):
                if Path(dst) == windows / "xenogears.exe":
                    Path(dst).write_bytes(b"part")
                    raise OSError("copy stopped")
                return copyfile(src, dst, **kwargs)

            with patch.object(shutil, "copyfile", partial_copy):
                self.assertIn("copy stopped", str(self.failed_free_build(root)))
            self.assertEqual(list(out.iterdir()), [])

    def test_without_discs_removes_partial_checksum(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            out = root / "out"
            sums = out / "xenogears-pc-2026.11.0-us-executables.sha256"
            open_file = Path.open

            def open_output(path, *args, **kwargs):
                stream = open_file(path, *args, **kwargs)
                if path == sums:
                    write = stream.write

                    def partial_write(text):
                        write(text[:8])
                        raise OSError("checksum write stopped")

                    stream.write = partial_write
                return stream

            with patch.object(Path, "open", open_output):
                self.assertIn("checksum write stopped", str(self.failed_free_build(root)))
            self.assertEqual(list(out.iterdir()), [])

    def test_without_discs_rejects_missing_linux_executable(self):
        """A Linux build that returns normally but installs no bin/xenogears: build_free refuses it and writes
        neither the folder's executable nor the executables' checksum file."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            checkout, ubuntu, out = root / "checkout", root / "ubuntu", root / "fresh-out"
            (checkout / "port/link-tables/us").mkdir(parents=True)
            (checkout / "port/link-tables/us/asm-layout.json").write_text("{}")
            (ubuntu / release.UBUNTU_MARK).parent.mkdir(parents=True)
            (ubuntu / release.UBUNTU_MARK).touch()
            returned = []

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                if "bash" in command[0]:
                    stage = build / "us-stage"
                    for rel in release.SCHEMAS["linux"]:  # both schemas, and no executable
                        (stage / rel).parent.mkdir(parents=True, exist_ok=True)
                        (stage / rel).write_text(rel)
                    self.assertFalse((stage / release.EXECUTABLE["linux"]).exists())
                returned.append(command[-2:] if "bash" in command[0] else command[-1:])

            self.assertFalse(out.exists())
            args = argparse.Namespace(out=out, scratch=root, region="us", reproduce=False, tables=None, only="linux")
            with patch.object(release, "ROOT", checkout), patch.object(release, "builder", side_effect=builder), \
                 patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(release.ReleaseError, r"left no bin/xenogears$"):
                    release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
            # the fake Linux build ran and returned normally: the refusal is build_free's own output check
            self.assertEqual(returned, [("/work/source/tools/pc_sources.py",), ("us", "v2026.11.0")])
            folder, sums = "xenogears-pc-2026.11.0-linux-x86_64", "xenogears-pc-2026.11.0-us-executables.sha256"
            self.assertFalse((out / folder / release.EXECUTABLE["linux"]).exists())
            self.assertFalse((out / sums).exists())
            self.assertFalse(list(root.glob(".xenogears-release-*")))

    def test_without_discs_rejects_missing_linux_schema(self):
        """A Linux build that returns normally with its executable and the Original's schema but no Enhanced
        state schema: build_free refuses it and writes neither the released folder nor its checksum file."""
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            checkout, ubuntu, out = root / "checkout", root / "ubuntu", root / "fresh-out"
            (checkout / "port/link-tables/us").mkdir(parents=True)
            (checkout / "port/link-tables/us/asm-layout.json").write_text("{}")
            (ubuntu / release.UBUNTU_MARK).parent.mkdir(parents=True)
            (ubuntu / release.UBUNTU_MARK).touch()
            enhanced = release.SCHEMAS["linux"][1]
            returned = []

            def builder(rootfs, tree, build, *command, out=None, writable=False):
                if "bash" in command[0]:
                    stage = build / "us-stage"
                    self.installed(stage)  # the executable and both schemas, then the Enhanced's is lost
                    executable = stage / release.EXECUTABLE["linux"]
                    executable.chmod(executable.stat().st_mode | stat.S_IXUSR)
                    (stage / enhanced).unlink()
                    self.assertTrue((stage / release.SCHEMAS["linux"][0]).is_file())
                returned.append(command[-2:] if "bash" in command[0] else command[-1:])

            self.assertFalse(out.exists())
            args = argparse.Namespace(out=out, scratch=root, region="us", reproduce=False, tables=None, only="linux")
            with patch.object(release, "ROOT", checkout), patch.object(release, "builder", side_effect=builder), \
                 patch.object(release.shutil, "which", return_value="bwrap"), contextlib.redirect_stdout(io.StringIO()):
                with self.assertRaisesRegex(release.ReleaseError,
                                            r"the builder left no share/xenogears-pc/xenogears-enhanced\.xgschema$"):
                    release.build_free(args, root / "cache", ubuntu, root / "mingw", "v2026.11.0")
            # the fake Linux build ran and returned normally: the refusal is build_free's own stage check
            self.assertEqual(returned, [("/work/source/tools/pc_sources.py",), ("us", "v2026.11.0")])
            folder, sums = "xenogears-pc-2026.11.0-linux-x86_64", "xenogears-pc-2026.11.0-us-executables.sha256"
            self.assertFalse(out.exists())
            self.assertFalse((out / folder).exists())
            self.assertFalse((out / sums).exists())
            self.assertFalse(list(root.glob(".xenogears-release-*")))

    def test_without_discs_builds_windows_in_its_builder_and_compares_it(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            checkout, mingw, cache = root / "checkout", root / "mingw", root / "cache"
            cache.mkdir()
            # both engines' Windows tables; the Original's set records the executable, the Enhanced's does not yet
            config, enhanced = (checkout / "port/link-tables/us" / f"{engine}-windows-x86_64" for engine in release.ENGINES)
            for folder in (config, enhanced):
                folder.mkdir(parents=True)
                (folder / "facts.json").write_text("{}")
            (checkout / "port/link-tables/us/asm-layout.json").write_text("{}")
            record = json.dumps({"version": 1, "file": "xenogears.exe", "sources": "d1",
                                 "sha256": hashlib.sha256(b"xenogears.exe").hexdigest()})
            (config / release.RECORD).write_text(record)
            (mingw / release.MINGW_MARK).parent.mkdir(parents=True)
            (mingw / release.MINGW_MARK).touch()
            built = []

            def windows(work, mingw_, cache_, region, tag, *, audit, tables, both_releases):
                self.assertFalse(both_releases)
                built.append((mingw_, region, tag, audit, tables))
                return self.installed(work / "windows-stage", "windows", exe=self.bytes_.get("xenogears.exe", "xenogears.exe"))

            def run_once(out, reproduce=False):
                args = argparse.Namespace(out=out, scratch=root, region="us", reproduce=reproduce, tables=None,
                                          only="windows")
                with patch.object(release, "ROOT", checkout), patch.object(release, "run") as ran, \
                     patch.object(release, "windows_executable", side_effect=windows), \
                     patch.object(release, "builder") as linux, \
                     patch.object(release.release_inputs, "tree_digest", return_value="d1"), \
                     patch.object(release.shutil, "which", return_value="bwrap"), \
                     contextlib.redirect_stdout(io.StringIO()) as said:
                    release.build_free(args, cache, root / "ubuntu", mingw, "v2026.11.0")
                linux.assert_not_called()
                self.assertIn("check", ran.call_args.args)  # the library sources are checked first
                return said.getvalue()

            self.bytes_ = {}
            said = run_once(root / "out")
            # no audit without the images; no tables written
            self.assertEqual(built, [(mingw, "us", "v2026.11.0", False, False)])
            made = hashlib.sha256(b"xenogears.exe").hexdigest()
            self.assertIn(f"xenogears.exe {made}: the bytes of the disc-backed build the original engine's tables were "
                          "made with", said)
            self.assertIn(f"xenogears.exe {made}: nothing to compare (the enhanced engine's tables record no executable)",
                          said)
            folder, sums = "xenogears-pc-2026.11.0-windows-x64", "xenogears-pc-2026.11.0-us-executables.sha256"
            self.assertEqual(sorted(p.name for p in (root / "out").iterdir()), sorted([folder, sums]))
            self.assertEqual((root / "out" / sums).read_text(), f"{made}  {folder}/xenogears.exe\n")  # one executable
            self.assertEqual(sorted(p.name for p in (root / "out" / folder).iterdir()),
                             sorted(["xenogears.exe", *release.SCHEMAS["windows"]]))
            with self.assertRaisesRegex(release.ReleaseError, "^--reproduce: the enhanced engine's tables record no "
                                                              "xenogears.exe built from these sources$"):
                run_once(root / "out2", reproduce=True)
            (enhanced / release.RECORD).write_text(record)  # both sets record it: reproduced
            said = run_once(root / "out2", reproduce=True)
            self.assertEqual(said.count("(payload audit passed there)"), 2)
            self.bytes_ = {"xenogears.exe": "other bytes"}
            with self.assertRaisesRegex(release.ReleaseError, "xenogears.exe is .* not reproduced"):
                run_once(root / "out3")
            self.assertFalse((root / "out3").exists())
            for n, folder in enumerate((enhanced, config)):  # a build of both engines links from both sets
                (folder / "facts.json").unlink()
                with self.subTest(without=folder.name), self.assertRaisesRegex(release.ReleaseError, "no Windows tables for us"):
                    run_once(root / f"out{4 + n}")
                (folder / "facts.json").write_text("{}")
            self.assertEqual(len(built), 4)  # never built without both sets


class BothReleasesOptionTests(unittest.TestCase):
    """--both-releases of the build scripts, each really run: the shell scripts with stand-ins for the commands
    they run, packaging/deb_ubuntu.py with its run() and builder checks replaced. No game build."""
    ON, OFF = "-DXG_BOTH_RELEASES=ON", "-DXG_BOTH_RELEASES=OFF"
    IDS = {"": "0xa1ull", "enhanced": "0xa2ull", "jp": "0xb1ull", "jp-enhanced": "0xb2ull"}
    # Records its arguments; for tools/build_windows.sh also leaves what the script reads of a configured build
    # (the SDL3 package it resolved, each part's netplay id) and what its install puts in the folder.
    CMAKE = """#!/usr/bin/env python3
import json, os, sys
from pathlib import Path
args = sys.argv[1:]
with open(os.environ["STUB_LOG"], "a") as log:
    log.write(json.dumps(args) + "\\n")
sdl3 = os.environ.get("STUB_SDL3")
if sdl3 and args[0] == "-S":
    build = Path(args[args.index("-B") + 1])
    build.mkdir(parents=True, exist_ok=True)
    (build / "CMakeCache.txt").write_text(f"SDL3_DIR:PATH={sdl3}\\n")
    for part, number in json.loads(os.environ["STUB_IDS"]).items():
        (build / part / "gen").mkdir(parents=True, exist_ok=True)
        (build / part / "gen/netplay_compat.h").write_text(f"#define XG_NETPLAY_COMPAT {number}\\n")
elif sdl3 and args[0] == "--install":
    Path(args[args.index("--prefix") + 1]).mkdir(parents=True)
"""

    def setUp(self):
        scratch = tempfile.TemporaryDirectory(prefix="both releases ")
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name)
        self.log = self.root / "cmake.log"
        self.executable(self.root / "bin/cmake", self.CMAKE)
        self.env = {**os.environ, "PATH": f"{self.root / 'bin'}{os.pathsep}{os.environ.get('PATH', os.defpath)}",
                    "STUB_LOG": str(self.log)}

    @staticmethod
    def executable(path: Path, text: str) -> None:
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(text)
        path.chmod(0o755)

    def ran(self) -> list[list[str]]:
        """The stand-ins' recorded command lines since the last look."""
        lines = self.log.read_text().splitlines() if self.log.exists() else []
        self.log.unlink(missing_ok=True)
        return [json.loads(line) for line in lines]

    def test_linux_release_option(self):
        """Run build-linux-release.sh with every command recorded. Only deb_ubuntu.py gets the option."""
        stub = f"""#!{sys.executable}
import json, os, sys
with open(os.environ["STUB_LOG"], "a") as log:
    log.write(json.dumps([os.path.basename(sys.argv[0]), *sys.argv[1:]]) + "\\n")
"""
        for name in ("python3", "cmake", "dpkg-deb"):
            self.executable(self.root / "bin" / name, stub)
        tag, archive = "v2026.11.0", "a package.deb"

        def run(*options):
            return subprocess.run(["bash", str(packaging / "build-linux-release.sh"), tag, archive, *options],
                                  env=self.env, cwd=self.root, capture_output=True, text=True, timeout=60)

        for options in ([], ["--both-releases"]):
            with self.subTest(options=options):
                result = run(*options)
                self.assertEqual(result.returncode, 0, result.stderr)
                self.assertEqual(self.ran(), [
                    ["python3", "-I", "-B", "/work/source/packaging/deb_ubuntu.py", "--source", "/work/source",
                     "--build-dir", "/work/build/both", "--tag", tag, "--out-dir", "/work/out",
                     "--write-tables", *options],
                    ["cmake", "--install", "/work/build/both", "--prefix", "/work/build/us-stage", "--strip"],
                    ["dpkg-deb", "--extract", f"/work/out/{archive}", "/work/build/stage"],
                    ["python3", "-I", "-B", "/work/source/packaging/linux_release.py", "package", "--tag", tag,
                     "--stage", "/work/build/stage/usr", "--out-dir", "/work/out", "--ver", "us",
                     "--build", "/work/build/both"]])
        for options in (["--both-release"], [""], ["--both-releases", "extra"]):
            with self.subTest(options=options):
                result = run(*options)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(f"argument '{options[-1]}'", result.stderr)
                self.assertEqual(self.ran(), [])

    def linux(self, *args) -> subprocess.CompletedProcess:
        return subprocess.run(["bash", str(packaging / "build-linux-executables.sh"), *args], env=self.env,
                              cwd=self.root, capture_output=True, text=True, timeout=60)

    def test_linux_executables_option(self):
        """build-linux-executables.sh: the three cmake commands with --both-releases, alone and with --write-tables
        in either order; without it exactly the arguments of before."""
        for region, options, more in (("us", (), []), ("jp", (), []),
                                      ("us", ("--write-tables",), ["-DXG_WRITE_LINK_TABLES=ON"]),
                                      ("jp", ("--write-tables",), ["-DXG_WRITE_LINK_TABLES=ON"]),
                                      ("us", ("--both-releases",), [self.ON]),
                                      ("us", ("--write-tables", "--both-releases"), ["-DXG_WRITE_LINK_TABLES=ON", self.ON]),
                                      ("us", ("--both-releases", "--write-tables"), ["-DXG_WRITE_LINK_TABLES=ON", self.ON])):
            with self.subTest(region=region, options=options):
                result = self.linux(region, "v2026.11.0", *options)
                self.assertEqual(result.returncode, 0, result.stderr)
                build = f"/work/build/{region}-both"
                self.assertEqual(self.ran(), [
                    ["-S", "/work/source/port", "-B", build, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                     f"-DXG_VERSION={region.upper()}", "-DXG_ENGINE=both", "-DXG_EXTRAS=ON",
                     "-DXG_PACKAGE_VERSION=2026.11.0", *more],
                    ["--build", build, "--target", "xenogears"],
                    ["--install", build, "--prefix", f"/work/build/{region}-stage", "--strip"]])

    def test_linux_executables_refusals(self):
        """build-linux-executables.sh: --both-releases for jp and any other extra argument stop it, cmake never run."""
        jp = "--both-releases is for region us, not jp"
        for args, message in ((("jp", "v2026.11.0", "--both-releases"), jp),
                              (("jp", "v2026.11.0", "--write-tables", "--both-releases"), jp),
                              (("jp", "v2026.11.0", "--both-releases", "--write-tables"), jp),
                              (("us", "v2026.11.0", "--both-release"), "unknown argument '--both-release'"),
                              (("us", "v2026.11.0", "--write-tables", "extra"), "unknown argument 'extra'"),
                              (("us", "v2026.11.0", "extra", "--both-releases"), "unknown argument 'extra'")):
            with self.subTest(args=args):
                result = self.linux(*args)
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)
                self.assertEqual(self.ran(), [])

    def windows_tree(self) -> Path:
        """A tree of tools/build_windows.sh alone, its helpers standing in (each leaves its name in helpers.log)."""
        tree = self.root / "tree"
        for helper in ("build_sdl3_mingw.sh", "build_glslang_mingw.sh", "build_dav1d_mingw.sh"):
            self.executable(tree / "tools" / helper, f'#!/bin/sh\necho {helper} >> "$STUB_HELPERS"\n')
        for tool in ("pc_sources.py", "payloadcheck.py"):
            (tree / "tools" / tool).write_text("import os, sys\nwith open(os.environ['STUB_HELPERS'], 'a') as log:\n"
                                               "    print(os.path.basename(sys.argv[0]), file=log)\n")
        shutil.copyfile(root / "tools/build_windows.sh", tree / "tools/build_windows.sh")
        prefix = self.root / "sdl3"
        for folder in (prefix / "lib/cmake/SDL3", prefix / "share/licenses/SDL3", tree / "port/third_party/imgui"):
            folder.mkdir(parents=True)
        (prefix / "share/licenses/SDL3/LICENSE.txt").write_text("SDL3 licence")
        (tree / "port/third_party/imgui/LICENSE.txt").write_text("imgui licence")
        for name in ("XG_WIN_BUILD", "XG_WIN_BUILD_ENHANCED"):
            self.env.pop(name, None)
        self.env.update(STUB_SDL3=str(prefix / "lib/cmake/SDL3"), STUB_HELPERS=str(self.root / "helpers.log"),
                        STUB_IDS=json.dumps(self.IDS))
        return tree

    def windows(self, tree: Path, *args) -> subprocess.CompletedProcess:
        return subprocess.run(["bash", str(tree / "tools/build_windows.sh"), *args], env=self.env, cwd=self.root,
                              capture_output=True, text=True, timeout=60)

    def test_windows_builder_option(self):
        """tools/build_windows.sh: --both-releases configures the US build of both engines with XG_BOTH_RELEASES=ON,
        in the build folder it has without the option, which then passes OFF; the log, the README and the netplay
        summary speak of both releases with it and of the one release without."""
        tree, out = self.windows_tree(), self.root / "out"
        both = "Building US and JP, both engines of both releases (Release)"
        four = ("us original netplay compat: 0xa1ull\nus enhanced netplay compat: 0xa2ull\n"
                "jp original netplay compat: 0xb1ull\njp enhanced netplay compat: 0xb2ull\n")
        two = "original netplay compat: 0xa1ull\nenhanced netplay compat: 0xa2ull\n"
        for options, flag, version, engine, folder, log, readme, compat in (
                (("--both-releases",), self.ON, "US", "both", "win-us", both, "US and JP versions", four),
                ((), self.OFF, "US", "both", "win-us", "Building US, both engines (Release)", "US version", two),
                (("--dist", "--write-tables", "--engine", "both", "--both-releases"), self.ON, "US", "both",
                 "win-us-dist", both, "US and JP versions", four),
                (("--both-releases", "--dist", "--no-audit"), self.ON, "US", "both", "win-us-dist", both,
                 "US and JP versions", four),
                (("--dist", "--release", "2026.12.08.1"), self.OFF, "US", "both", "win-us-dist",
                 "Building US, both engines (Release)", "US version", two),
                (("--jp",), self.OFF, "JP", "both", "win-jp", "Building JP, both engines (Release)", "JP version", two),
                (("--engine", "original"), self.OFF, "US", "original", "win-us", "Building US, original engine (Release)",
                 "US version", "original netplay compat: 0xa1ull\n")):
            with self.subTest(options=options):
                result = self.windows(tree, *options, str(out))
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
                configure, *rest = self.ran()
                build = str(tree / "build/pc" / folder)
                self.assertEqual(configure[:4], ["-S", str(tree / "port"), "-B", build])
                self.assertEqual([a for a in configure if a.startswith("-DXG_BOTH_RELEASES=")], [flag])
                self.assertIn(f"-DXG_VERSION={version}", configure)
                self.assertIn(f"-DXG_ENGINE={engine}", configure)
                self.assertIn(f"-DXG_WRITE_LINK_TABLES={'ON' if '--write-tables' in options else 'OFF'}", configure)
                # The release that the executable's details name; none is passed as none, over one in the folder's cache.
                self.assertIn(f"-DXG_PACKAGE_VERSION={'2026.12.08.1' if '--release' in options else ''}", configure)
                self.assertEqual([args[:2] for args in rest], [["--build", build], ["--install", build]])
                self.assertIn(f"{log} in {build}\n", result.stdout)
                self.assertTrue(result.stdout.endswith("\n" + compat), result.stdout)
                self.assertEqual(result.stderr, "")
                text = (out / "README.txt").read_bytes().decode()
                self.assertEqual(text.count("\n"), text.count("\r\n"))
                made = r"2026\.12\.08\.1" if "--release" in options else r"\S+, 20\d\d-\d\d-\d\d"
                self.assertRegex(text, rf"\AXenogears PC port, {readme}, Windows x86-64 \(Release, {made}\)\r\n")
                self.assertEqual("Xenogears (Japan) (Disc 1).cue" in text, flag == self.ON or version == "JP")
                self.assertEqual("It also holds both releases, each with both engines" in text, flag == self.ON)

    def test_windows_builder_refusals(self):
        """tools/build_windows.sh: --both-releases with --jp or one engine, or --release without --dist or a version,
        stops it, in either order, before any helper or cmake runs and with the output folder as it was."""
        tree, out = self.windows_tree(), self.root / "out"
        out.mkdir()
        (out / "keep").write_text("kept")
        jp = "--both-releases is the US build around both releases' parts: not with --jp"
        for options, message in ((("--jp", "--both-releases"), jp), (("--both-releases", "--jp"), jp),
                                 (("--both-releases", "--jp", "--dist", "--write-tables"), jp),
                                 (("--both-releases", "--engine", "original"), "not --engine original"),
                                 (("--engine", "enhanced", "--both-releases"), "not --engine enhanced"),
                                 (("--release", "2026.12.08.1"), "--release is for a --dist build"),
                                 (("--dist", "--release", ""), "--release takes a version")):
            with self.subTest(options=options):
                result = self.windows(tree, *options, str(out))
                self.assertNotEqual(result.returncode, 0)
                self.assertIn(message, result.stderr)
                self.assertEqual(self.ran(), [])
                self.assertFalse((self.root / "helpers.log").exists())
                self.assertEqual([p.name for p in out.iterdir()], ["keep"])
        result = self.windows(tree, "--help")  # the header comment
        self.assertEqual(result.returncode, 0)
        self.assertIn("--both-releases (off by default): xenogears.exe plays the US and the Japanese", result.stdout)

    def deb_ubuntu(self, *options, configure_status: int = 0):
        """packaging/deb_ubuntu.py's main() with options: its status, the argv of each command it would run, and
        what it said on stderr."""
        import importlib.util
        spec = importlib.util.spec_from_file_location("deb_ubuntu", packaging / "deb_ubuntu.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        source, build, out = self.root / "source", self.root / "deb-build", self.root / "deb-out"
        for name in module.SOURCE_INPUTS:
            (source / name).parent.mkdir(parents=True, exist_ok=True)
            (source / name).write_text("fixture")
        shutil.rmtree(out, ignore_errors=True)
        commands = {}

        def run(step, argv, env):
            commands[step] = [str(a) for a in argv]
            if step == "package":
                out.mkdir()
                for suffix in ("", ".sha256", ".cdx.json"):
                    (out / f"xenogears-pc_2026.11.0_amd64.deb{suffix}").write_text("fixture")
            return subprocess.CompletedProcess(argv, configure_status if step == "configure" else 0, "amd64\n", "")

        argv = ["deb_ubuntu.py", "--source", str(source), "--build-dir", str(build), "--tag", "v2026.11.0",
                "--out-dir", str(out), *options]
        with patch.object(module, "run", side_effect=run), patch.object(module, "check_os"), \
             patch.object(module.shutil, "which", side_effect=lambda tool: f"/fixture/{tool}"), \
             patch.object(sys, "argv", argv), contextlib.redirect_stdout(io.StringIO()), \
             contextlib.redirect_stderr(io.StringIO()) as stderr:
            try:
                status = module.main()
            except SystemExit as stop:
                status = stop.code
        self.documented = ["/fixture/cmake", "-S", str(source.resolve() / "port"), "-B", str(build.resolve()), "-G", "Ninja",
                           "-DCMAKE_BUILD_TYPE=Release", "-DXG_VERSION=US", "-DXG_ENGINE=both", "-DXG_EXTRAS=ON",
                           "-DXG_PACKAGE_VERSION=2026.11.0"]
        return status, commands, stderr.getvalue()

    def test_deb_ubuntu_option(self):
        """packaging/deb_ubuntu.py: --both-releases adds -DXG_BOTH_RELEASES=ON to the configure argv, which without
        it is exactly the documented one; nothing else it runs changes."""
        tables = "-DXG_WRITE_LINK_TABLES=ON"
        packages = []
        for options, more in (((), []), (("--write-tables",), [tables]), (("--both-releases",), [self.ON]),
                              (("--write-tables", "--both-releases"), [tables, self.ON]),
                              (("--both-releases", "--write-tables"), [tables, self.ON])):
            with self.subTest(options=options):
                status, commands, stderr = self.deb_ubuntu(*options)
                self.assertEqual((status, stderr), (0, ""))
                self.assertEqual(list(commands), ["architecture", "configure", "package"])
                self.assertEqual(commands["configure"], [*self.documented, *more])
                packages.append(commands["package"])
        self.assertTrue(all(argv == packages[0] for argv in packages))

    def test_deb_ubuntu_refusals(self):
        """packaging/deb_ubuntu.py: a misspelt or valued --both-releases is a usage error with no command run; a
        configure that fails with it stops before the package step."""
        for option in ("--both-release", "--both-releases=OFF"):
            with self.subTest(option=option):
                status, commands, stderr = self.deb_ubuntu(option)
                self.assertEqual((status, commands), (2, {}))
                self.assertIn(option.split("=")[0], stderr)
        status, commands, stderr = self.deb_ubuntu("--both-releases", configure_status=1)
        self.assertEqual((status, list(commands)), (1, ["architecture", "configure"]))
        self.assertIn("deb_ubuntu: FAILED at step configure: cmake exit status 1", stderr)


if __name__ == "__main__":
    unittest.main()
