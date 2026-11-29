#!/usr/bin/env bash
# The executable with both engines for one region, built inside the cached Ubuntu
# root filesystem and installed, stripped, into /work/build/<region>-stage: the
# executable the release's packages hold and its two state schemas, without the
# packaging.
#
#   build-linux-executables.sh <us|jp> <tag> [--write-tables]
#
# The configuration is the release's (packaging/deb_ubuntu.py, build-linux-release.sh):
# one build, /work/build/<region>-both, with -DXG_ENGINE=both, whose Enhanced engine
# is built in its enhanced/ folder. The link reads the PS1 split where the source
# tree has one (asm/<region>, from a disc); with --write-tables such a build leaves
# each engine's link tables in that engine's folder, <region>-both/link-tables and
# <region>-both/enhanced/link-tables (tools/link_tables.py gathers them). A tree
# without a split links from port/link-tables, and no disc is read
# (port/CMakeLists.txt XG_LINK_FROM).
set -euo pipefail

region="$1"
tag="$2"
tables=()
[ "${3:-}" = --write-tables ] && tables=(-DXG_WRITE_LINK_TABLES=ON)
source=/work/source
build=/work/build

cmake -S "$source/port" -B "$build/$region-both" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DXG_VERSION="${region^^}" -DXG_ENGINE=both -DXG_EXTRAS=ON -DXG_PACKAGE_VERSION="${tag#v}" "${tables[@]}"
cmake --build "$build/$region-both" --target xenogears
cmake --install "$build/$region-both" --prefix "$build/$region-stage" --strip
