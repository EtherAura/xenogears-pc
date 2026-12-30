#!/usr/bin/env bash
# The Windows build of the PC port (x86-64, MinGW-w64 cross-compiled on
# Linux) and its folder to run from, in one command.
#
#   tools/build_windows.sh [--jp] [--debug] [--dist [--release VERSION] [--no-audit]] [--write-tables]
#                          [--engine original|enhanced|both] [--both-releases] [OUTDIR]
#
# One executable with both engines by default (--engine both; docs/ENGINE_PLAN.md,
# port/CMakeLists.txt XG_ENGINE=both): xenogears.exe holds the Original (the game
# as shipped) and the Enhanced, and starts the one the player's setting names
# (settings.ini engine=, chosen on the first run's setup screen or in the
# settings menu, where a change of engine restarts the game; XG_ENGINE in the
# environment picks for one run; port/src/launcher/engines.c). This is the
# build a release hands out. --engine original or enhanced builds that engine
# alone, for development: xenogears.exe with the Original only, or
# xenogears-enhanced.exe.
#
# --both-releases (off by default): xenogears.exe plays the US and the Japanese
# discs (port/CMakeLists.txt XG_BOTH_RELEASES). It holds four parts, both engines
# of both releases, and the disc it starts from picks the release. It is the US
# build with both engines, in the US build's folder, so --jp and --engine original
# or enhanced are refused with it. The Japanese release's Original engine is
# built in <build>/jp and its Enhanced engine in <build>/jp-enhanced. The link
# needs both releases' data: asm/us and asm/jp, or both releases' link tables.
#
# --dist: a build to hand out (-DXG_DIST=ON, xg-4oq.9). Its executable names no
# folder of this machine (no compiled-in default disc image: with none saved
# or beside the executable, the disc setup opens), it has a build folder of its
# own (build/pc/win-<ver>-dist, or -enhanced-dist for the Enhanced alone, so a
# development build is not rebuilt), and tools/payloadcheck.py --dist must pass
# the executable before anything is installed into OUTDIR. Its link and strip
# date the PE headers from SOURCE_DATE_EPOCH or --release (otherwise 0), so two
# builds of one tree are the same bytes. --no-audit leaves the payload audit
# out, for a checkout without the disc images (packaging/build_release.py's
# build from a release's link tables, which compares the executable with the
# audited one the tables record instead).
#
# --release: the release that a --dist build is for (its tag without the v), for the details that Windows shows of
# the executable (port/cmake/xenogears.rc) and for README.txt. Without it the details' version is 0.0.0.0, and
# README.txt names the commit and the day.
#
# --write-tables: the build also writes its link tables (port/CMakeLists.txt
# XG_WRITE_LINK_TABLES; tools/link_tables.py gathers them), one set for each
# engine: a build of both writes the Original's to <build>/link-tables and the
# Enhanced's to <build>/enhanced/link-tables; a build of one engine writes
# that engine's to <build>/link-tables. With --both-releases the Japanese
# release's two are written as well, to <build>/jp/link-tables and
# <build>/jp-enhanced/link-tables.
#
# 1. SDL3 for MinGW, once (tools/build_sdl3_mingw.sh, from the local tarball),
#    and Khronos glslang for the shader presets when its tarball is there
#    (tools/build_glslang_mingw.sh; without it the build has no presets),
#    and dav1d for the movie packs' AV1 videos likewise (tools/build_dav1d_mingw.sh);
# 2. the source lists (tools/pc_sources.py);
# 3. CMake with port/cmake/mingw-w64-x86_64.cmake, one build: both engines, or
#    the Original alone, in build/pc/win-<ver> ($XG_WIN_BUILD if set); the
#    Enhanced alone in build/pc/win-<ver>-enhanced ($XG_WIN_BUILD_ENHANCED if
#    set). Release, or with --debug Debug and unstripped. A build of both
#    engines builds the Enhanced's part in a build inside it, <build>/enhanced
#    (and with --both-releases the Japanese parts in <build>/jp and
#    <build>/jp-enhanced);
# 4. after the build and any required payload audit pass, clear OUTDIR
#    (default build/pc/dist/xenogears-<ver>-windows-x86_64) and install with cmake:
#    xenogears.exe (xenogears-enhanced.exe for the Enhanced alone), the state
#    schema of each engine in it (xenogears.xgschema, xenogears-enhanced.xgschema;
#    with --both-releases also the Japanese release's, xenogears-jp.xgschema and
#    xenogears-enhanced-jp.xgschema),
#    SDL3.dll, COPYING.txt (the port's licence), the libraries' licences (SDL3,
#    Dear ImGui, the jukebox font, glslang and dav1d when linked) and a
#    README.txt. The two engines' netplay compatibility ids differ (the engines
#    never play together): gen/netplay_compat.h in <build>, and in a build of
#    both the Enhanced's in <build>/enhanced. The two releases' ids differ too:
#    with --both-releases the Japanese ones are in <build>/jp and
#    <build>/jp-enhanced.
#
# Needs x86_64-w64-mingw32-gcc/ld/objcopy, cmake, ninja, glslc, the host gcc
# (pc_link's layout probes) and, like every PC build, the PS1 build's data
# assembly from the player's disc (tools/configure.py), or link tables
# (port/link-tables) made with the same compilers. The release builds this in
# its own builder (packaging/mingw_debian.Dockerfile). The executable holds
# no module data from that disc: it reads it from the player's image at every
# start (port/src/system/gamedata.c; tools/payloadcheck.py checks the build).
#
# Test under Wine (winevulkan), headless, as on Linux. Name the disc (or set
# XG_DISC): headless, with no argument, it uses the build's default image or exits
# with status 1 (the setup screen opens only when someone can answer it).
#   XG_HEADLESS=1 XG_SETTINGS=none XG_DUMP_FRAMES=frames/ SDL_VIDEO_DRIVER=offscreen \
#       SDL_AUDIO_DRIVER=dummy wine build/pc/win-us/xenogears.exe \
#       "bin/Xenogears (USA) (Disc 1)/Xenogears (USA) (Disc 1).cue"
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VER=US
TYPE=Release
OUT=
DIST=0
AUDIT=1
TABLES=OFF
ENGINE=both
RELEASES=OFF
RELEASE=
while [ $# -gt 0 ]; do
    case "$1" in
        --jp) VER=JP ;;
        --debug) TYPE=Debug ;;
        --dist) DIST=1 ;;
        --no-audit) AUDIT=0 ;;
        --release) shift; RELEASE="${1:-}"; [ -n "$RELEASE" ] || { echo "--release takes a version" >&2; exit 1; } ;;
        --write-tables) TABLES=ON ;;
        --engine) shift; case "${1:-}" in
                      original|enhanced|both) ENGINE="$1" ;;
                      *) echo "--engine takes original, enhanced or both" >&2; exit 1 ;;
                  esac ;;
        --both-releases) RELEASES=ON ;;
        -h|--help) sed -n '2,/^set -euo/{/^set -euo/d;s/^# \{0,1\}//;p}' "$0"; exit 0 ;;
        -*) echo "unknown option $1" >&2; exit 1 ;;
        *) OUT="$1" ;;
    esac
    shift
done
ver="$(echo "$VER" | tr 'A-Z' 'a-z')"
[ "$AUDIT" = 1 ] || [ "$DIST" = 1 ] || { echo "--no-audit is for a --dist build" >&2; exit 1; }
[ -z "$RELEASE" ] || [ "$DIST" = 1 ] || { echo "--release is for a --dist build" >&2; exit 1; }
if [ "$RELEASES" = ON ]; then
    [ "$VER" = US ] || { echo "--both-releases is the US build around both releases' parts: not with --jp" >&2; exit 1; }
    [ "$ENGINE" = both ] || { echo "--both-releases needs both engines (--engine both), not --engine $ENGINE" >&2; exit 1; }
fi
# A build to hand out: keep the clock out of the libraries as well.
[ "$DIST" = 1 ] && export SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-0}"
suffix=
dist=OFF
[ "$DIST" = 1 ] && suffix=-dist && dist=ON
# One build. Both engines and the Original alone share a folder; the Enhanced alone has its own.
BUILD="${XG_WIN_BUILD:-$ROOT/build/pc/win-$ver$suffix}"
EXE=xenogears.exe
if [ "$ENGINE" = enhanced ]; then
    BUILD="${XG_WIN_BUILD_ENHANCED:-$ROOT/build/pc/win-$ver-enhanced$suffix}"
    EXE=xenogears-enhanced.exe
fi
OUT="${OUT:-$ROOT/build/pc/dist/xenogears-$ver-windows-x86_64}"
PY="$ROOT/.venv/bin/python"
[ -x "$PY" ] || PY=python3

log() { printf '\033[1;34m==>\033[0m %s\n' "$*"; }

"$ROOT/tools/build_sdl3_mingw.sh"
"$ROOT/tools/build_glslang_mingw.sh"
"$ROOT/tools/build_dav1d_mingw.sh"

log "Source lists"
"$PY" "$ROOT/tools/pc_sources.py" >/dev/null

strip=()
[ "$TYPE" = Release ] && strip=(--strip)
what="$ENGINE engine"
[ "$ENGINE" = both ] && what="both engines"
version="$VER"
[ "$RELEASES" = ON ] && version="US and JP" && what="both engines of both releases"
log "Building $version, $what ($TYPE) in $BUILD"
cmake -S "$ROOT/port" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE="$TYPE" -DXG_VERSION="$VER" -DXG_ENGINE="$ENGINE" \
    -DXG_BOTH_RELEASES="$RELEASES" -DXG_DIST="$dist" -DXG_PACKAGE_VERSION="$RELEASE" -DXG_WRITE_LINK_TABLES="$TABLES" \
    -DPython3_EXECUTABLE="$PY" \
    --toolchain "$ROOT/port/cmake/mingw-w64-x86_64.cmake" >/dev/null
cmake --build "$BUILD"
if [ "$DIST" = 1 ] && [ "$AUDIT" = 1 ]; then
    log "Checking $BUILD/$EXE (no retail data, no path of this machine)"
    "$PY" "$ROOT/tools/payloadcheck.py" --dist --build "$BUILD" --exe "$BUILD/$EXE"
fi
# CMake installs the runtime from the SDL3 package it resolved for this build.
sdl3_dir="$(sed -n 's/^SDL3_DIR:[^=]*=//p' "$BUILD/CMakeCache.txt")"
if [ -z "$sdl3_dir" ]; then
    echo "SDL3_DIR not found in $BUILD/CMakeCache.txt" >&2
    exit 1
fi
sdl3_license="$sdl3_dir/../../../share/licenses/SDL3/LICENSE.txt"
if [ ! -f "$sdl3_license" ]; then
    echo "SDL3 licence not found: $sdl3_license" >&2
    exit 1
fi
log "Installing $EXE into $OUT"
rm -rf "$OUT"
cmake --install "$BUILD" --prefix "$OUT" "${strip[@]}" >/dev/null
cp "$sdl3_license" "$OUT/LICENSE-SDL3.txt"
cp "$ROOT/port/third_party/imgui/LICENSE.txt" "$OUT/LICENSE-imgui.txt"

if [ "$VER" = JP ]; then disc="Xenogears (Japan) (Disc 1)"; else disc="Xenogears (USA) (Disc 1)"; fi
rev="$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo unknown)"
dirty="$(git -C "$ROOT" status --porcelain --untracked-files=no 2>/dev/null | head -1 || true)"
[ -n "$dirty" ] && rev="$rev+changes"
made="$rev, $(date +%Y-%m-%d)"
[ -z "$RELEASE" ] || made="$RELEASE" # (so that a release's files are the same whatever day they are built on)
# What the README says of the engines in this executable.
case "$ENGINE" in
    both) engines="  $EXE holds both engines: the Original (the game as shipped) and
  the Enhanced (smoother field motion at 60 Hz, the half-resolution
  large-surfaces option, and more to come). Choose one on the first run's
  setup screen, or later in the settings menu (F1 > System > Engine and updates). The
  choice is remembered, and a change of engine restarts the game." ;;
    original) engines="  This build holds the Original engine alone: the game as shipped." ;;
    enhanced) engines="  This build holds the Enhanced engine alone (smoother field motion at
  60 Hz, the half-resolution large-surfaces option, and more to come)." ;;
esac
versions="$VER version"
if [ "$RELEASES" = ON ]; then
    versions="US and JP versions"
    engines="$engines
  It also holds both releases, each with both engines: the disc it starts from
  picks the release. For the Japanese one, start it with
  \"Xenogears (Japan) (Disc 1).cue\", or choose that disc in the disc setup."
fi
sed 's/$/\r/' > "$OUT/README.txt" <<EOF
Xenogears PC port, $versions, Windows x86-64 ($TYPE, $made)

Run
  $EXE "C:\\path\\to\\$disc.cue"
  or drop the .cue onto $EXE. The .cue's .bin files sit next to it.
$engines
  With no argument it uses the disc saved by the disc setup (%XG_DISC%
  overrides it). The first start, with none saved, opens the disc setup with
  "$disc.cue" beside $EXE, else
  bin\\$disc\\$disc.cue beside it, and saves your
  choice; $EXE --setup opens it again. Disc 2 is the image of the
  same name with "Disc 2" beside Disc 1, or the one chosen in the setup.

Needs
  64-bit Windows and a GPU driver with Vulkan 1.3. SDL3.dll stays beside
  the exe.

Controls
  Keyboard: arrows, X Cross, C Circle, Z Square, S Triangle, Q/E L1/R1,
  1/3 L2/R2, Enter Start, Backspace Select. Gamepads work through SDL.
  F1 (or the gamepad's Guide button, or both sticks clicked) opens the
  settings menu: display, sound, controls, memory cards, discs. The game
  pauses while it is open.

The game's module data is read from your own disc image at every start.
Keep this build for your own use.

Licence: GNU GPL v3 or later, see COPYING.txt; SDL3, Dear ImGui and the jukebox font keep their own licences.
EOF

log "Done: $OUT"
ls -l "$OUT"
# BEGIN netplay compatibility summary
compat() {
    local header="$2/gen/netplay_compat.h" id
    [[ "$header" = /* ]] || header="$PWD/$header"
    if id=$(grep -Eom1 '0x[0-9a-f]+ull' "$header" 2>/dev/null); then
        printf '%s netplay compat: %s\n' "$1" "${id%%$'\n'*}"
    else
        printf 'warning: %s netplay compat: no ID in %s\n' "$1" "$header" >&2
    fi
}
if [ "${RELEASES:-OFF}" = ON ]; then
    compat "us original" "$BUILD"
    compat "us enhanced" "$BUILD/enhanced"
    compat "jp original" "$BUILD/jp"
    compat "jp enhanced" "$BUILD/jp-enhanced"
elif [ "$ENGINE" = both ]; then
    compat original "$BUILD"
    compat enhanced "$BUILD/enhanced"
else
    compat "$ENGINE" "$BUILD"
fi
# END netplay compatibility summary
