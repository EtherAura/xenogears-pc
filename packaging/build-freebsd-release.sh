#!/bin/sh
# The FreeBSD release package, built on FreeBSD 15 amd64: the US and Japanese builds of both engines,
# each installed into a stage of its own, then checked and packaged by packaging/freebsd_release.py.
#
#   sh packaging/build-freebsd-release.sh --version VERSION --out DIR [--build-root DIR] [--jobs N]
#
# Run it from a checkout prepared as the building page's FreeBSD section says: the pinned PS1
# compiler in tools/toolchain, the Python tools in .venv, and the player's US and Japanese Disc 1
# extracted into disc/ (tools/extract.py). The module images are read for the build and for each
# executable's payload audit; no game data goes into the package. VERSION is the release tag
# without its v. The package and its .sha256 are written into DIR as new files.
#
# PYTHON names the checkout's Python (default .venv/bin/python), XG_SCHEMA_GCC the GCC the state
# schemas are read with (default gcc14).
set -eu

usage() {
    echo "usage: sh packaging/build-freebsd-release.sh --version VERSION --out DIR [--build-root DIR] [--jobs N]" >&2
    exit 2
}

version= out= build_root= jobs=4
while [ $# -gt 0 ]; do
    case "$1" in
        --version) [ $# -ge 2 ] || usage; version=$2; shift 2 ;;
        --out) [ $# -ge 2 ] || usage; out=$2; shift 2 ;;
        --build-root) [ $# -ge 2 ] || usage; build_root=$2; shift 2 ;;
        --jobs) [ $# -ge 2 ] || usage; jobs=$2; shift 2 ;;
        *) usage ;;
    esac
done
[ -n "$version" ] && [ -n "$out" ] || usage
case "$jobs" in ''|*[!0-9]*) usage ;; esac

if [ "$(uname -s) $(uname -m)" != "FreeBSD amd64" ]; then
    echo "build-freebsd-release: run it on FreeBSD amd64, not $(uname -s) $(uname -m)" >&2
    exit 1
fi

root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
# The state schemas are read with llvm-dwarfdump, which FreeBSD's base system lacks: the newest llvmNN package's.
if ! command -v llvm-dwarfdump >/dev/null 2>&1; then
    llvm=$(ls -d /usr/local/llvm[0-9]*/bin 2>/dev/null | sort -V | tail -n 1)
    [ -z "$llvm" ] || PATH="$llvm:$PATH"
fi
python=${PYTHON:-$root/.venv/bin/python}
gcc=${XG_SCHEMA_GCC:-$(command -v gcc14 || true)}
build_root=${build_root:-$root/build/freebsd-release}
if [ ! -x "$python" ] || [ -z "$gcc" ]; then
    echo "build-freebsd-release: needs the checkout's Python ($python) and GCC 14 (gcc14, or XG_SCHEMA_GCC)" >&2
    exit 1
fi
mkdir -p "$out"
out=$(cd "$out" && pwd)
"$python" -I packaging/freebsd_release.py names --tag "v$version" >/dev/null
if [ ! -f build/pc/sources.cmake ]; then
    "$python" tools/configure.py
fi

# An XG_ENGINE=both build builds the Enhanced engine in a build of its own inside it, which takes
# its number of jobs from the environment.
export CMAKE_BUILD_PARALLEL_LEVEL="$jobs"
for region in us jp; do
    upper=$(printf '%s' "$region" | tr '[:lower:]' '[:upper:]')
    build="$build_root/$region"
    stage="$build_root/stage-$region"
    cmake -S port -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION="$upper" \
        -DXG_ENGINE=both -DXG_EXTRAS=ON -DXG_PACKAGE_VERSION="$version" -DXG_INSTALL_KIND=freebsd \
        -DXG_SCHEMA_GCC="$gcc" -DPython3_EXECUTABLE="$python"
    cmake --build "$build" --parallel "$jobs" --target xenogears
    rm -rf "$stage"
    cmake --install "$build" --strip --prefix "$stage"
done

"$python" -I packaging/freebsd_release.py package --tag "v$version" \
    --us-stage "$build_root/stage-us" --us-build "$build_root/us" \
    --jp-stage "$build_root/stage-jp" --jp-build "$build_root/jp" --out-dir "$out"
