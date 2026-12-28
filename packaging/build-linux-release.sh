#!/usr/bin/env bash
# Build inside the cached Ubuntu root filesystem with a private source tree.
#   build-linux-release.sh <tag> <archive> [--both-releases]
set -euo pipefail

tag="$1"
archive="$2"
releases=()
if [ "$#" -gt 2 ]; then
    if [ "$3" != --both-releases ]; then
        echo "build-linux-release: unknown argument '$3' (expected --both-releases)" >&2
        exit 1
    fi
    if [ "$#" -gt 3 ]; then
        echo "build-linux-release: unexpected argument '$4'" >&2
        exit 1
    fi
    releases=(--both-releases)
fi
source=/work/source
build=/work/build
out=/work/out

# One build for the DEB, the tarball, and both engines' link tables.
python3 -I -B "$source/packaging/deb_ubuntu.py" --source "$source" --build-dir "$build/both" \
    --tag "$tag" --out-dir "$out" --write-tables "${releases[@]}"

# The tarball's stage is the DEB's own files: the executable, its state schemas and the
# licences already audited there. Install the table-producing build separately so the driver
# can compare its executable to the package bytes.
cmake --install "$build/both" --prefix "$build/us-stage" --strip
dpkg-deb --extract "$out/$archive" "$build/stage"
python3 -I -B "$source/packaging/linux_release.py" package --tag "$tag" --stage "$build/stage/usr" \
    --out-dir "$out" --ver us --build "$build/both"
