#!/usr/bin/env bash
# SDL3 and dav1d for the Steam Deck's download, inside the cached Debian 13 root
# filesystem (steamdeck_debian.Dockerfile), from the sources tools/deps.json pins.
#
#   bash /work/source/packaging/build-steamdeck-libs.sh
#
# /work/source is the checkout, /work/cache the folder with the pinned tarballs
# (tools/deps.py checks each before it is used) and /work/build an empty folder:
# its libs/ gets libSDL3.so.0, libdav1d.so.7 and the licence of each, which
# packaging/steamdeck_release.py takes. No network. The same sources give the same
# bytes: no path, time or build number goes into either library.
set -euo pipefail

source=/work/source
build=/work/build
libs="$build/libs"
export XG_DEPS_CACHE="${XG_DEPS_CACHE:-/work/cache}"
jobs="$(nproc 2>/dev/null || echo 4)"
hardened="-fstack-protector-strong -D_FORTIFY_SOURCE=3 -ffile-prefix-map=$build/="
linked="-Wl,-z,relro,-z,now,-z,noexecstack,--build-id=none"

[ -z "$(ls -A "$build")" ] || { echo "build-steamdeck-libs: $build is not empty" >&2; exit 1; }
# On lines of their own: a tarball that is missing or not the pinned one stops the build here.
sdl3="$(python3 "$source/tools/deps.py" path sdl3)"
dav1d="$(python3 "$source/tools/deps.py" path dav1d)"
mkdir -p "$libs" "$build/SDL3" "$build/dav1d"

# SDL loads PipeWire, X11 and the rest by name when they are there (SDL_DEPS_SHARED): it
# needs none of them, and the archive holds none.
tar -xzf "$sdl3" -C "$build/SDL3" --strip-components=1 --no-same-owner
cmake -S "$build/SDL3" -B "$build/sdl3-build" -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_C_FLAGS="$hardened" -DCMAKE_SHARED_LINKER_FLAGS="$linked" \
    -DSDL_SHARED=ON -DSDL_STATIC=OFF -DSDL_DEPS_SHARED=ON \
    -DSDL_TESTS=OFF -DSDL_TEST_LIBRARY=OFF -DSDL_EXAMPLES=OFF
# What the game needs of it on a Deck: a header missing from the image turns one off without a word.
for name in SDL_AUDIO_DRIVER_PIPEWIRE SDL_AUDIO_DRIVER_PULSEAUDIO SDL_AUDIO_DRIVER_ALSA SDL_VIDEO_DRIVER_WAYLAND \
        SDL_VIDEO_DRIVER_X11 SDL_VIDEO_VULKAN SDL_JOYSTICK_LINUX SDL_JOYSTICK_HIDAPI HAVE_LIBUDEV_H HAVE_LIBDECOR_H \
        HAVE_DBUS_DBUS_H HAVE_IBUS_IBUS_H; do
    grep -qx "#define $name 1" "$build"/sdl3-build/include-config-*/build_config/SDL_build_config.h ||
        { echo "build-steamdeck-libs: SDL was configured without $name" >&2; exit 1; }
done
cmake --build "$build/sdl3-build" -j "$jobs"
strip --strip-unneeded -o "$libs/libSDL3.so.0" "$build/sdl3-build/libSDL3.so.0"
cp "$build/SDL3/LICENSE.txt" "$libs/LICENSE-SDL3.txt"

tar -xJf "$dav1d" -C "$build/dav1d" --strip-components=1 --no-same-owner
CFLAGS="$hardened" LDFLAGS="$linked" meson setup "$build/dav1d-build" "$build/dav1d" --buildtype release \
    --default-library shared -Denable_asm=true -Denable_tools=false -Denable_tests=false -Denable_examples=false
ninja -C "$build/dav1d-build" -j "$jobs"
strip --strip-unneeded -o "$libs/libdav1d.so.7" "$build/dav1d-build/src/libdav1d.so.7"
cp "$build/dav1d/COPYING" "$libs/LICENSE-dav1d.txt"

chmod 0644 "$libs"/*
( cd "$libs" && sha256sum -- * )
