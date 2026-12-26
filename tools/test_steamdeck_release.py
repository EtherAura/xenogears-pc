#!/usr/bin/env python3
"""packaging/steamdeck_release.py: the Steam Deck's archive from a Linux tarball and two libraries.

Every program here is a SYNTHETIC FIXTURE, linked from a few lines of C against a stand-in C library whose
functions carry the versions a test needs (GLIBC_2.41, GLIBC_2.43), so nothing depends on this machine's own. The
archive is opened and compared with the tarball independently of the helper, and each rule on what a Deck's dynamic
linker would refuse has a program that breaks it. That a real one starts there is not shown here."""

import contextlib
import hashlib
import io
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
import unittest
from pathlib import Path

sys.dont_write_bytecode = True
root = Path(__file__).resolve().parents[1]
packaging = root / "packaging"
if not (packaging / "steamdeck_release.py").is_file():
    packaging = root / "tools" / "publish" / "repo-port" / "packaging"
sys.path.insert(0, str(packaging))
import linux_release
import steamdeck_release as deck

CC = next((tool for tool in ("cc", "gcc", "clang") if shutil.which(tool)), None)
TAG, VERSION = "v2026.12.10.0", "2026.12.10.0"
LINUX = f"xenogears-pc-{VERSION}-linux-x86_64"
DECK = f"xenogears-pc-{VERSION}-steamdeck-x86_64"
RPATH = ("-Wl,--disable-new-dtags", "-Wl,-rpath,$ORIGIN/../lib")

LIBC = "int settled(void) { return 1; } int recent(void) { return 2; } int hidden(void) { return 3; }"
LIBC_MAP = "GLIBC_2.41 { global: settled; }; GLIBC_2.43 { global: recent; }; GLIBC_PRIVATE { global: hidden; };"
SDL = "int settled(void); int SDL_Init(void) { return settled(); } int SDL_Quit(void) { return 0; }"
SDL_MAP = "SDL3_0.0.0 { global: SDL_*; local: *; };"
DAV1D = "int settled(void); int dav1d_open(void) { return settled(); }"
GAME = ("int settled(void); int SDL_Init(void); int SDL_Quit(void); int dav1d_open(void); "
        "void start(void) { settled(); SDL_Init(); SDL_Quit(); dav1d_open(); }")


@unittest.skipUnless(CC and sys.platform == "linux" and os.uname().machine == "x86_64", "needs a C compiler on x86-64 Linux")
class SteamDeckReleaseTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.folder.cleanup)
        cls.work = Path(cls.folder.name)
        cls.count = 0
        cls.libc = cls.library("libc.so.6", LIBC, LIBC_MAP, ())
        cls.sdl = cls.library(deck.SDL, SDL, SDL_MAP, (cls.libc,))
        cls.dav1d = cls.library(deck.DAV1D, DAV1D, None, (cls.libc,))
        cls.game = cls.program(GAME)

    @classmethod
    def link(cls, name: str, code: str, *options, libraries=()) -> Path:
        cls.count += 1
        folder = cls.work / str(cls.count)
        folder.mkdir()
        (folder / "a.c").write_text(code)
        subprocess.run([CC, "-O1", "-fPIC", "-nostdlib", "-fno-builtin", "-o", folder / name, folder / "a.c",
                        "-Wl,--no-as-needed", *options, *libraries, "-Wl,--allow-shlib-undefined"], check=True)
        return folder / name

    @classmethod
    def library(cls, name: str, code: str, versions: str | None, libraries, *options, soname: str | None = None) -> Path:
        if versions:
            cls.count += 1
            script = cls.work / f"{cls.count}.map"
            script.write_text(versions)
            options += (f"-Wl,--version-script={script}",)
        return cls.link(name, code, "-shared", f"-Wl,-soname,{soname or name}", *options, libraries=libraries)

    @classmethod
    def program(cls, code: str, *options, libraries=None) -> Path:
        return cls.link("xenogears", code, "-pie", "-Wl,-e,start", *(options or RPATH),
                        libraries=(cls.sdl, cls.dav1d, cls.libc) if libraries is None else libraries)

    @contextlib.contextmanager
    def inputs(self, game: Path | None = None, **changed):
        """A release's Linux tarball with its .sha256, and the libraries' folder (changed: other bytes by name,
        None for no such file)."""
        with tempfile.TemporaryDirectory(dir=self.work) as temp:
            folder = Path(temp)
            files = {"bin/xenogears": (game or self.game).read_bytes(), "share/applications/xenogears.desktop": b"[entry]\n",
                     "share/doc/xenogears-pc/COPYING": b"a licence\n",
                     "share/doc/xenogears-pc/LICENSE-dav1d.txt": b"dav1d's, as the game's sources have it\n",
                     "share/xenogears-pc/xenogears.xgschema": b"XGSCHEMA original",
                     "share/xenogears-pc/xenogears-enhanced.xgschema": b"XGSCHEMA enhanced",
                     "share/xenogears-pc/release.txt": linux_release.release_text(VERSION),
                     "recomplauncher.json": b"{}\n"}
            libs = {deck.SDL: self.sdl.read_bytes(), deck.DAV1D: self.dav1d.read_bytes(),
                    "LICENSE-SDL3.txt": b"SDL's licence\n", "LICENSE-dav1d.txt": b"dav1d's own licence\n"}
            for name, data in changed.items():
                held = files if "/" in name else libs
                if data is None:
                    del held[name]
                else:
                    held[name] = data
            tarball = folder / f"{LINUX}.tar.gz"
            with tarball.open("wb") as out:
                linux_release.write_tarball(out, LINUX, [
                    {"rel": rel, "data": data, "mode": 0o755 if rel == "bin/xenogears" else 0o644}
                    for rel, data in sorted(files.items())], folders=(*linux_release.FOLDERS, "lib"))
            digest = hashlib.sha256(tarball.read_bytes()).hexdigest()
            tarball.with_name(tarball.name + ".sha256").write_text(f"{digest}  {tarball.name}\n")
            (folder / "libs").mkdir()
            for name, data in libs.items():
                (folder / "libs" / name).write_bytes(data)
            yield folder, tarball, files, libs

    def refused(self, message: str, game: Path | None = None, **changed) -> None:
        with self.inputs(game, **changed) as (folder, tarball, _, _):
            with self.assertRaisesRegex(deck.ReleaseError, message):
                deck.package(TAG, tarball, folder / "libs", folder / "out")
            self.assertFalse((folder / "out").exists(), "nothing is written")

    def test_the_archive_is_the_linux_tarball_and_its_libraries(self):
        with self.inputs() as (folder, tarball, files, libs):
            made = deck.package(TAG, tarball, folder / "libs", folder / "out")
            archive = folder / "out" / f"{DECK}.tar.gz"
            self.assertEqual(sorted(p.name for p in (folder / "out").iterdir()), [archive.name, f"{archive.name}.sha256"])
            digest = hashlib.sha256(archive.read_bytes()).hexdigest()
            self.assertEqual((folder / "out" / f"{archive.name}.sha256").read_text(), f"{digest}  {archive.name}\n")
            self.assertEqual(made["digest"], digest)
            self.assertEqual(made["program"][0], "bin/xenogears: starts with GLIBC_2.41; SteamOS 3.8 has GLIBC_2.41")
            got = {}
            with tarfile.open(archive) as members:
                for member in members:
                    self.assertTrue(member.name == DECK or member.name.startswith(f"{DECK}/"), member.name)
                    self.assertEqual((member.uid, member.gid, member.uname, member.gname, member.mtime), (0, 0, "", "", 0))
                    if member.isdir():
                        self.assertEqual(member.mode, 0o755)
                        continue
                    self.assertTrue(member.isreg(), member.name)
                    rel = member.name.removeprefix(f"{DECK}/")
                    self.assertEqual(member.mode, 0o755 if rel == "bin/xenogears" else 0o644, rel)
                    got[rel] = members.extractfile(member).read()
            want = {**files, "lib/libSDL3.so.0": libs[deck.SDL], "lib/libdav1d.so.7": libs[deck.DAV1D],
                    "share/doc/xenogears-pc/LICENSE-SDL3.txt": b"SDL's licence\n",
                    "share/doc/xenogears-pc/LICENSE-dav1d.txt": b"dav1d's own licence\n",
                    "share/xenogears-pc/release.txt": files["share/xenogears-pc/release.txt"]
                    + b"platform=steamdeck-x86_64\n"}
            self.assertEqual(got, want)
            self.assertIn(b"\nkind=tarball\nplatform=steamdeck-x86_64\n", got["share/xenogears-pc/release.txt"])
            deck.package(TAG, tarball, folder / "libs", folder / "again")
            self.assertEqual((folder / "again" / archive.name).read_bytes(), archive.read_bytes())
            before = {p.name: p.read_bytes() for p in (folder / "out").iterdir()}
            with self.assertRaisesRegex(deck.ReleaseError, "nothing is overwritten"):
                deck.package(TAG, tarball, folder / "libs", folder / "out")
            self.assertEqual({p.name: p.read_bytes() for p in (folder / "out").iterdir()}, before)

    def test_the_japanese_schemas_go_along(self):
        schemas = {f"share/xenogears-pc/xenogears{engine}-jp.xgschema": b"XGSCHEMA Japanese" + engine.encode()
                   for engine in ("", "-enhanced")}
        with self.inputs(**schemas) as (folder, tarball, _, _):
            deck.package(TAG, tarball, folder / "libs", folder / "out")
            with tarfile.open(folder / "out" / f"{DECK}.tar.gz") as members:
                self.assertEqual({rel: members.extractfile(f"{DECK}/{rel}").read() for rel in schemas}, schemas)

    def test_a_program_newer_than_steamos_is_refused(self):
        late = GAME.replace("{ settled();", "{ settled(); recent();").replace("int settled", "int recent(void); int settled", 1)
        self.refused(r"bin/xenogears asks for GLIBC_2\.43 of libc\.so\.6, newer than SteamOS 3\.8 has", self.program(late))
        self.refused(r"GLIBC_PRIVATE of libc\.so\.6, newer", self.program(late.replace("recent", "hidden")))
        code = SDL.replace("return settled();", "return recent();").replace("int settled", "int recent", 1)
        sdl = self.library(deck.SDL, code, SDL_MAP, (self.libc,))
        self.refused(r"libSDL3\.so\.0 asks for GLIBC_2\.43", **{deck.SDL: sdl.read_bytes()})

    def test_the_program_must_look_in_its_own_folder_first(self):
        for options in (("-Wl,--build-id=none",), ("-Wl,--enable-new-dtags", RPATH[1]),
                        (RPATH[0], "-Wl,-rpath,/opt/lib:$ORIGIN/../lib")):
            with self.subTest(options=options):
                self.refused(r"looks for its libraries in .*, not in \$ORIGIN/\.\./lib by an RPATH", self.program(GAME, *options))

    def test_only_the_archives_own_libraries_and_the_systems(self):
        other = self.library("libjpeg.so.62", "int jpeg(void) { return 0; }", None, ())
        self.refused(r"bin/xenogears needs libjpeg\.so\.62, which neither this archive nor every SteamOS has",
                     self.program(GAME, libraries=(self.sdl, self.dav1d, self.libc, other)))
        self.refused(r"bin/xenogears does not ask for libdav1d\.so\.7",
                     self.program(GAME.replace("int dav1d_open(void);", "").replace("dav1d_open();", ""),
                                  libraries=(self.sdl, self.libc)))
        sdl = self.library(deck.SDL, SDL, SDL_MAP, (self.libc, other))
        self.refused(r"libSDL3\.so\.0 needs libjpeg\.so\.62: it must load them by name", **{deck.SDL: sdl.read_bytes()})
        sdl = self.library(deck.SDL, SDL, SDL_MAP, (self.libc,), "-Wl,-rpath,/opt/lib")
        self.refused(r"libSDL3\.so\.0 has a library path of its own", **{deck.SDL: sdl.read_bytes()})
        sdl = self.library(deck.SDL, SDL, SDL_MAP, (self.libc,), soname="libSDL3.so.1")
        self.refused(r"libSDL3\.so\.0 calls itself libSDL3\.so\.1", **{deck.SDL: sdl.read_bytes()})
        sdl = self.library(deck.SDL, SDL + ' const char* SDL_File(void) { return "/work/build/SDL3/a.c"; }', SDL_MAP,
                           (self.libc,))
        self.refused(r"libSDL3\.so\.0 names the folder it was built in", **{deck.SDL: sdl.read_bytes()})

    def test_the_libraries_have_what_the_program_takes(self):
        older = self.library(deck.SDL, SDL.replace("int SDL_Quit(void) { return 0; }", ""), SDL_MAP, (self.libc,))
        self.refused(r"libSDL3\.so\.0 has no SDL_Quit \(1 of the 2 functions bin/xenogears takes from it\)",
                     **{deck.SDL: older.read_bytes()})
        plain = self.library(deck.SDL, SDL, None, (self.libc,))
        self.refused(r"libSDL3\.so\.0 has no version SDL3_0\.0\.0", **{deck.SDL: plain.read_bytes()})
        self.refused(r"libdav1d\.so\.7: not a dynamic x86-64 ELF file", **{deck.DAV1D: b"\x7fELF, cut off"})
        self.refused(r"libdav1d\.so\.7: not a dynamic x86-64 ELF file", **{deck.DAV1D: self.dav1d.read_bytes()[:400]})

    def test_the_inputs_must_be_whole(self):
        self.refused(r"holds libSDL3\.so\.0, libdav1d\.so\.7, LICENSE-SDL3\.txt, not the files|holds .*, not the files",
                     **{"LICENSE-dav1d.txt": None})
        self.refused("not the files", **{"README": b"more"})
        self.refused("is not UTF-8 text", **{"LICENSE-SDL3.txt": b"\xff\xfe"})
        self.refused(r"already holds lib/libSDL3\.so\.0", **{"lib/libSDL3.so.0": b"a library"})
        self.refused("holds no share/xenogears-pc/xenogears-enhanced.xgschema",
                     **{"share/xenogears-pc/xenogears-enhanced.xgschema": None})
        japanese = ("share/xenogears-pc/xenogears-jp.xgschema", "share/xenogears-pc/xenogears-enhanced-jp.xgschema")
        for held, lost in (japanese, japanese[::-1]):   # both or neither: an executable of both releases has the two
            self.refused(f"holds no {lost}", **{held: b"XGSCHEMA one of the Japanese release's"})
        self.refused("its share/xenogears-pc/release.txt is not the one of",
                     **{"share/xenogears-pc/release.txt": linux_release.release_text("2026.12.09.0")})
        with self.inputs() as (folder, tarball, _, _):
            tarball.with_name(tarball.name + ".sha256").write_text("0" * 64 + f"  {tarball.name}\n")
            with self.assertRaisesRegex(deck.ReleaseError, "is not the SHA-256 of"):
                deck.package(TAG, tarball, folder / "libs", folder / "out")
            with self.assertRaisesRegex(deck.ReleaseError, "the Linux tarball of this release"):
                deck.package("v2026.12.11.0", tarball, folder / "libs", folder / "out")
            self.assertFalse((folder / "out").exists())

    def test_the_command(self):
        with contextlib.redirect_stdout(io.StringIO()) as said:
            self.assertEqual(deck.main(["names", "--tag", TAG]), 0)
        self.assertEqual(said.getvalue(), f"version={VERSION}\nfolder={DECK}\ntarball={DECK}.tar.gz\nsha256={DECK}.tar.gz.sha256\n")
        with contextlib.redirect_stderr(io.StringIO()) as said:
            self.assertEqual(deck.main(["names", "--tag", "2026.12.10.0"]), 1)
        self.assertIn("steamdeck_release: release tag '2026.12.10.0' is not", said.getvalue())
        with self.inputs() as (folder, tarball, _, _):  # as a checkout runs it, from another folder
            done = subprocess.run([sys.executable, "-I", "-B", packaging / "steamdeck_release.py", "package", "--tag", TAG,
                                   "--linux", tarball, "--libs", folder / "libs", "--out-dir", folder / "out"],
                                  cwd=folder, capture_output=True, text=True)
            self.assertEqual((done.returncode, done.stderr), (0, ""))
            self.assertIn(f"tarball={folder / 'out' / DECK}.tar.gz\n", done.stdout)


if __name__ == "__main__":
    unittest.main()
