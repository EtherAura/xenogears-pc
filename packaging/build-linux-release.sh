#!/usr/bin/env bash
# Build inside the cached Ubuntu root filesystem with a private source tree.
set -euo pipefail

tag="$1"
archive="$2"
source=/work/source
build=/work/build
out=/work/out

# One build for the DEB, the tarball, and both engines' link tables.
python3 -I -B "$source/packaging/deb_ubuntu.py" --source "$source" --build-dir "$build/both" \
    --tag "$tag" --out-dir "$out" --write-tables

# The tarball's stage is the DEB's own files: the executable, its two state schemas and the
# licences already audited there. Install the table-producing build separately so the driver
# can compare its executable to the package bytes.
cmake --install "$build/both" --prefix "$build/us-stage" --strip
dpkg-deb --extract "$out/$archive" "$build/stage"
python3 -I -B "$source/packaging/linux_release.py" package --tag "$tag" --stage "$build/stage/usr" \
    --out-dir "$out" --ver us --build "$build/both"
