#!/bin/sh
# Build the native save-state gate package from a tagged source archive.
set -eu

source_archive=$1
version=$2
retail=$3
root=$4
jobs=$5
export PATH="${XG_FREEBSD_TOOLS:-/usr/local/llvm19/bin}:/usr/local/bin:/usr/local/sbin:/usr/bin:/usr/sbin:/bin"

test "$(uname -sm)" = 'FreeBSD amd64'
test -d "$retail/disc"
test -x "$retail/.venv/bin/python"
mkdir -p "$root/source" "$root/out"
cd "$root/source"
if [ ! -f "$root/.configured" ]; then
    tar -xzf "$source_archive" --strip-components 1
    ln -sfn "$retail/.venv" .venv
    ln -sfn "$retail/tools/toolchain" tools/toolchain
    ln -sfn "$retail/disc" disc
    .venv/bin/python tools/configure.py
    touch "$root/.configured"
fi

# A region's package folder holds one executable with both engines (port/CMakeLists.txt
# XG_ENGINE=both) and each engine's schema of it beside it, under the name that engine looks
# for: xenogears.xgschema is the Original's, xenogears-enhanced.xgschema the Enhanced's. The
# build makes the Enhanced engine in a build of its own inside it, which takes its number of
# jobs from the environment, not from --parallel below.
export CMAKE_BUILD_PARALLEL_LEVEL="$jobs"
stage="$root/package"
metadata="$root/metadata"
mkdir -p "$metadata"
plist="$metadata/plist"
: > "$plist"
for region in us jp; do
    upper=$(printf '%s' "$region" | tr '[:lower:]' '[:upper:]')
    prefix="usr/local/libexec/xenogears-pc/$region"
    mkdir -p "$stage/$prefix"
    build="$root/build-$upper-both"
    cmake -S port -B "$build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DXG_VERSION="$upper" \
        -DXG_ENGINE=both -DXG_DIST=ON -DXG_STATE_SCHEMA=ON \
        -DXG_SCHEMA_GCC="${XG_FREEBSD_GCC:-/usr/local/bin/gcc14}" -DPython3_EXECUTABLE="$PWD/.venv/bin/python"
    cmake --build "$build" --parallel "$jobs" --target xenogears
    install -m 0755 "$build/xenogears" "$stage/$prefix/xenogears"
    llvm-strip --strip-debug "$stage/$prefix/xenogears"
    printf '/%s/xenogears\n' "$prefix" >> "$plist"
    for schema in xenogears.xgschema xenogears-enhanced.xgschema; do
        install -m 0644 "$build/$schema" "$stage/$prefix/$schema"
        .venv/bin/python tools/state_schema.py --verify "$stage/$prefix/$schema" \
            --image "$stage/$prefix/xenogears" --stripped --portable
        printf '/%s/%s\n' "$prefix" "$schema" >> "$plist"
    done
done

cat > "$metadata/+MANIFEST" <<EOF
name: xenogears-pc
version: $version
origin: games/xenogears-pc
comment: Xenogears native state compatibility build
desc: Xenogears native executables and schemas for release validation against retail discs
maintainer: EtherAura
www: https://github.com/EtherAura/xenogears-pc
prefix: /usr/local
EOF
pkg create -r "$stage" -m "$metadata" -p "$plist" -o "$root/out"
name="xenogears-pc-$version-freebsd15-amd64.pkg"
mv -f "$root/out/xenogears-pc-$version.pkg" "$root/out/$name"
cd "$root/out"
digest=$(/sbin/sha256 -q "$name")
printf '%s  %s\n' "$digest" "$name" > "$name.sha256"
