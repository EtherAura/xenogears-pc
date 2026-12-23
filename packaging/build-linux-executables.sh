#!/usr/bin/env bash
# The executable with both engines for one region, built inside the cached Ubuntu
# root filesystem and installed, stripped, into /work/build/<region>-stage: the
# executable the release's packages hold and its two state schemas, without the
# packaging.
#
#   build-linux-executables.sh <us|jp> <tag> [--write-tables] [--both-releases]
#
# The two options go in either order; any other argument is refused.
#
# The configuration is the release's (packaging/deb_ubuntu.py, build-linux-release.sh):
# one build, /work/build/<region>-both, with -DXG_ENGINE=both, whose Enhanced engine
# is built in its enhanced/ folder. The link reads the PS1 split where the source
# tree has one (asm/<region>, from a disc); with --write-tables such a build leaves
# each engine's link tables in that engine's folder, <region>-both/link-tables and
# <region>-both/enhanced/link-tables (tools/link_tables.py gathers them). A tree
# without a split links from port/link-tables, and no disc is read
# (port/CMakeLists.txt XG_LINK_FROM).
#
# --both-releases (off by default): the one executable plays the US and the Japanese
# discs (-DXG_BOTH_RELEASES=ON). It is the US build, so the region is us: us-both also
# builds the Japanese release's Original and Enhanced engines, in its jp/ and
# jp-enhanced/ folders, and the stage holds their two state schemas as well. The link
# needs both releases' splits (asm/us and asm/jp) or both releases' link tables; with
# --write-tables jp/ and jp-enhanced/ hold a link-tables folder each, too.
set -euo pipefail

region="$1"
tag="$2"
tables=()
releases=()
for option in "${@:3}"; do
    case "$option" in
        --write-tables) tables=(-DXG_WRITE_LINK_TABLES=ON) ;;
        --both-releases) releases=(-DXG_BOTH_RELEASES=ON) ;;
        *) echo "build-linux-executables: unknown argument '$option' (--write-tables, --both-releases)" >&2; exit 1 ;;
    esac
done
if [ "${#releases[@]}" != 0 ] && [ "$region" != us ]; then
    echo "build-linux-executables: --both-releases is for region us, not $region:" \
        "the build around both releases' parts is the US one" >&2
    exit 1
fi
source=/work/source
build=/work/build

cmake -S "$source/port" -B "$build/$region-both" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DXG_VERSION="${region^^}" -DXG_ENGINE=both -DXG_EXTRAS=ON -DXG_PACKAGE_VERSION="${tag#v}" \
    "${tables[@]}" "${releases[@]}"
cmake --build "$build/$region-both" --target xenogears
cmake --install "$build/$region-both" --prefix "$build/$region-stage" --strip
