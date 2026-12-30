English | [日本語](building-ja.md)

# Building

The port is built from source with your own discs. The executable carries no
game data: at every start it reads the game from your disc image, which must
be the release the build was made for.

## Requirements

- Linux x86-64 with bash, curl, tar, git, make, gcc and cpp, Python 3, Ninja
  and CMake 3.25 or newer.
- A C and C++ compiler, SDL 3, the Vulkan headers and `glslc`.
- LLVM's `llvm-dwarfdump`, which writes each build's state schema: with it,
  a save state slot loads in other versions of the port too, and optional
  [Achievements](achievements.md) are available (`-DXG_STATE_SCHEMA=OFF`
  builds without both).
- A GPU and driver with Vulkan 1.1 or later.
- Optional: Khronos glslang (shader presets) and dav1d (AV1 movie packs).
- Your discs as Redump `.cue`/`.bin` images: US (SLUS-00664) or Japanese
  (SLPS-01160).

No root access is needed. `tools/setup.sh` puts the PS1 toolchain in
`tools/toolchain` and the Python packages in `.venv`.

### FreeBSD amd64

FreeBSD 15.1 builds use Clang and the `binutils`, `cmake-core`, `ninja`,
`sdl3`, `shaderc`, `vulkan-headers`, and `vulkan-loader` packages. Follow the
matching build's FreeBSD setup for the pinned PS1 compiler and Python tools.
Give CMake a fresh build directory so it finds GNU `ld.bfd` and `objcopy`
for the relocatable game modules. The regular build targets below work
with the same checked retail inputs.

Every release has a FreeBSD package, built on FreeBSD 15.1 amd64 from the
release's source. To build it yourself, extract both discs (US and JP Disc 1)
and run, from that checkout:

```sh
sh packaging/build-freebsd-release.sh --version VERSION --out release
```

It builds the US and Japanese executables with both engines (it also needs
`gcc14` and an `llvm` package for the state schemas), checks each against
your module images as the Linux tarball's are checked, and writes
`xenogears-pc-VERSION-freebsd15-amd64.pkg` and its `.sha256` into `release`.

## Steps

```bash
tools/setup.sh
source .venv/bin/activate      # fish: source .venv/bin/activate.fish
```

Put the images under `bin/` with their Redump names, a folder per disc:

```
bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).cue + .bin
bin/Xenogears (USA) (Disc 2)/Xenogears (USA) (Disc 2).cue + .bin
```

Only disc 1 is needed to build. Then:

```bash
python tools/extract.py us     # the game's code files, checked against retail
python tools/configure.py us   # split them and write build.ninja
ninja                          # rebuild every module and check it byte for byte
python tools/pc_sources.py     # source lists for CMake
cmake -S port -B build/pc/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION=US -DXG_EXTRAS=ON
cmake --build build/pc/release
build/pc/release/xenogears --setup
```

For the Japanese release use `jp` and `-DXG_VERSION=JP`, in its own build
folder (for example `build/pc/release-jp`).

## First start

![The setup screen](img/building-setup.png)

`--setup` opens the setup screen. Choose the folder with your images (it
finds both discs, also in folders three levels down) and, optionally, a PS1
BIOS. Without a BIOS only the save names on the memory card screens and some
scrolling text stay blank. The same page sets the languages: the game's text
or a translation, the movies' voices and subtitles, and the battle voices
([Translations and mods](translations.md#choose-a-translation)). Later starts
use the saved paths. To run setup again later, pass `--setup` or choose
**Run the setup again...** under F1 > System > Discs and BIOS > Setup.

Settings, memory cards and save states are kept in
`~/.local/share/xenogears/` (Windows: `%APPDATA%\xenogears\`), or beside the
game in a portable copy ([Where your files are](gameplay.md#where-your-files-are)).

## Enhanced engine

The port has two engines: Original, the game as the PlayStation ran it, and
Enhanced, the port's own. Every executable in a release package has both;
the FreeBSD package has one per region. Choose the engine on the first run's
setup screen or in F1 > System > Engine and updates > Engine; a change restarts
the game.

`-DXG_ENGINE=both` builds that executable. It builds both engines, so it
takes about twice as long. For development, `-DXG_ENGINE=original` (the
default, used in the steps above) and `-DXG_ENGINE=enhanced` each build one
engine alone, as `xenogears` and `xenogears-enhanced`. Build the second into
`build/pc/enhanced`, or put it beside `xenogears`, and F1 > System > Engine and updates > Engine
switches between the two.

## Windows

After the steps above, `tools/build_windows.sh [--jp] [--debug] [OUTDIR]`
cross-builds for Windows with MinGW-w64. It needs `x86_64-w64-mingw32-gcc`,
CMake, Ninja, `glslc` and three source tarballs: SDL 3, and for the shader
presets and the movie packs' AV1 videos, glslang and dav1d (Meson). Their
versions, URLs and SHA-256 sums are in `tools/deps.json`;
`python tools/deps.py fetch` downloads them into `tools/toolchain-src` and
keeps only files whose sum matches. The build itself downloads nothing.
`--dist` makes a build to hand out, with no path of the build machine in its
executable and no link time in its header. The result, in
`build/pc/dist/xenogears-us-windows-x86_64` by default, holds `xenogears.exe`,
which has both engines, and `SDL3.dll`. Releases are built the same way inside
a pinned Debian build environment with its MinGW-w64 (below), not with the
host's.

## Desktop release packages

Download the amd64 `.deb` from the [releases page](https://github.com/EtherAura/xenogears-pc/releases/latest)
and run `sudo apt install ./FILE.deb`, substituting the downloaded filename.
Ubuntu 26.04 LTS is the minimum supported Ubuntu release. The same package
installed and reached the disc setup screen on Debian Forky (testing).

On a Steam Deck with SteamOS 3.8 or later, take the `steamdeck-x86_64.tar.gz`
download (releases newer than v2026.12.24.0). It is the Linux build with SDL 3
and dav1d in a folder of its own: the game needs SDL 3.4, SteamOS 3.8 has 3.2,
and its system folders are read only. In Desktop Mode, extract it in your home
folder, start `bin/xenogears` once and choose your discs. Then right-click
`bin/xenogears` and choose **Add to Steam** to find the game in Gaming Mode,
under non-Steam games. It installs and starts on SteamOS 3.8.14 in a VM with
software Vulkan; it has not been tested on a Deck itself.

On Windows x64, run the `setup.exe` download to install the port. For a
portable copy, extract the `.zip` and launch `xenogears.exe` from the
extracted folder. Both downloads include the SDL runtime and need a Vulkan
driver as above.

[RecompLauncher](https://github.com/elripalda/RecompLauncher) can install,
start and update the port on Windows and Linux. The `.zip`, the Linux tarball
and the Steam Deck's archive (releases newer than v2026.12.24.0) hold its setup
file, `recomplauncher.json`: it asks for your images of both discs, keeps the
[save folder](gameplay.md#where-your-files-are) in `recompdata` inside the
game's folder, and can back up your saves. The first start still opens the
setup screen, for the optional BIOS and the languages. Play opens the game
directly. To choose a preset or engine before playing, set **Pre-game menu**
to **Always show** in RecompLauncher. **Use the game's setting** follows your
in-game choice. Neither option edits your settings file. The game leaves
updates to the launcher. Saves from before don't move by themselves: quit the game and
copy the contents of your earlier save folder into `recompdata`.

On FreeBSD 15 amd64, the release's package supports US and Japanese discs.
Install it with `pkg install ./xenogears-pc-VERSION-freebsd15-amd64.pkg`,
substituting the downloaded version. Its launcher, `xenogears-pc`, starts the
US build, and so does its desktop entry. For Japanese discs, run
`xenogears-pc --jp`. The `--jp` option belongs to this FreeBSD launcher only,
and it must come first: `xenogears-pc --jp --setup` opens the Japanese build's
setup screen, while a `--jp` after any other argument is passed to the US
build unchanged. The package holds one executable per region, and each has
both engines: choose Original or Enhanced on the first run's setup screen or
in F1 > System > Engine and updates > Engine. It needs a Vulkan driver as above.

On a Linux x86-64 host, the release command needs bubblewrap, Python 3 and
Docker. Docker prepares three cached build environments once: Ubuntu's for the
Linux build and the NSIS compiler, Debian's MinGW-w64 for the Windows build,
and Debian 13's for the two libraries in the Steam Deck's archive
(`packaging/deb_ubuntu.Dockerfile`, `packaging/mingw_debian.Dockerfile` and
`packaging/steamdeck_debian.Dockerfile`, each pinned by image digest and archive
snapshot, so everyone gets the same compilers). The builds run inside them,
offline.

```bash
bash build-release.sh --fetch-only --cache release-cache
bash build-release.sh --discs bin --cache release-cache --version YYYY.MM.DD.R --out release
```

The second command uses the US Disc 1 image and builds offline. The version is
YYYY.MM.N through 2026.11.40, and YYYY.MM.DD.R from 2026.12.01.0. It writes
the Linux tarball, the Steam Deck's archive, the Ubuntu amd64 `.deb`, and the
Windows installer and ZIP once their payload audits pass. Every package holds
one `xenogears` executable with both engines.

## Updates

In **Game setup**, **Presets** before play, or **F1 > System > Engine and
updates**, set **Check for updates** to **Ask at the next start** (the
default), **Once a day** or **Never**. The Windows installer offers the
same choices for the account running setup and keeps your current choice
by default. Silent upgrades leave it alone. Development builds save this
preference but never check.

You can also turn off checks with `update_check=off` in `settings.ini`.
Daily checks fetch two small files from GitHub, the update list and its
signature. If GitHub doesn't answer, the game asks the project's site
(exodus.agartha.digital). The request carries nothing about you or your copy, and a list
whose signature does not verify is ignored. On Linux and FreeBSD the check
uses the system's libcurl (`libcurl.so.4`; on FreeBSD the `curl` package);
without it there is no check.

When a new release is out, F1 > System > Engine and updates offers it. The Android
app, the Linux tarball, the Steam Deck's archive and the Windows installer and
ZIP copies install it themselves (Install and restart). The `.deb`, Arch, Gentoo and FreeBSD
packages only say that it is out; update them with the package manager (on
FreeBSD, `pkg install` the new release's `.pkg`). The first start after an
update shows a short notice, and **What changed** in F1 > System > Engine and updates
opens the release page for the running version. Save state slots
from a release that checks for updates load in the other such releases, older
and newer; a slot marked "This version only" loads only in the release that
made it.

Older releases had a second executable for the Enhanced engine, and their
update looks for it in the new release. If you play such a release with the
Enhanced engine and Install and restart fails, download the new release and
install it by hand once.

### APT repository

The releases are also an APT repository for the `.deb`, so `apt upgrade`
keeps the port up to date:

```bash
sudo install -d /etc/apt/keyrings
sudo curl -fsSLo /etc/apt/keyrings/xenogears-pc-archive-keyring.asc \
    https://github.com/EtherAura/xenogears-pc/releases/latest/download/xenogears-pc-archive-keyring.asc
echo 'deb [signed-by=/etc/apt/keyrings/xenogears-pc-archive-keyring.asc] https://github.com/EtherAura/xenogears-pc/releases/latest/download/ ./' \
    | sudo tee /etc/apt/sources.list.d/xenogears-pc.list
sudo apt update && sudo apt install xenogears-pc
```

`gpg --show-keys /etc/apt/keyrings/xenogears-pc-archive-keyring.asc` shows
the key; its fingerprint is `98D8 FE73 4486 2E22 A6CC 4BD1 F8DB C452 62B8 B7A6`.

## Building without a disc

A release's Linux and Windows executables can be rebuilt on a machine that
has no disc. Each release carries its link tables,
`xenogears-pc-VERSION-link-tables.tar.gz`. Check out the release's tag,
download that file, and run:

```bash
bash build-release.sh --tables xenogears-pc-VERSION-link-tables.tar.gz --out release
```

`--only linux` or `--only windows` builds one of them. It needs bubblewrap,
and Docker once to prepare the cached build environments and fetch the
Windows libraries' pinned sources (with network access); the build itself
runs offline. The tables hold addresses, sizes, offsets and hashes of the
game's data and never its bytes. The executables are the same either way:
they read the game from your own disc at every start.

The tables are made where the release is built, from the disc, with the
compilers of the release's build environments. With them is the SHA-256 of
each executable that build made and audited. With the sources of that
release, the command fails unless it made the same bytes; `--reproduce` also
fails when the sources are not the tables'. Nothing is packaged, because the
packages' payload audit needs the disc images. The repository's "Build
without a disc" workflow runs this for each release and compares the result
with the release's Linux tarball and Windows `.zip`.

A plain CMake build links from tables too when the checkout has no `asm/`
folder and the tables are extracted as `port/link-tables`
(`-DXG_LINK_FROM=tables` asks for them). They fit the build environments'
compilers: with another one the build stops at a stale source data plan
wherever that compiler lays an object's data out differently.

With the disc, `bash build-release.sh --discs bin --write-tables port/link-tables`
writes tables for your own checkout: it builds and audits the Linux and
Windows executables and packages nothing.
