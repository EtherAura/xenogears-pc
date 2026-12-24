# The Debian 13 amd64 builder for the two libraries the Steam Deck's download
# brings with it, SDL3 and dav1d: an image recipe only.
#
# The executable in that download is the Linux release's own, built by
# deb_ubuntu.Dockerfile (port/src/launcher/older_libm.c lets it start on a system
# older than its builder). Its libraries must do so too, and SteamOS 3.8 has
# glibc 2.41: Debian 13 has the same one, so what is built here asks for nothing
# newer. packaging/steamdeck_release.py checks both before it makes the archive.
#
# It installs GCC, CMake, Ninja, Meson and NASM, Python (tools/deps.py finds and
# checks the pinned sources) and the headers of what SDL finds on a player's
# system when the game starts: PipeWire, PulseAudio and ALSA, Wayland and X11,
# libdecor, DRM and GBM, udev, D-Bus, IBus, io_uring and libusb. SDL loads each
# by name if it is there (its CMake option SDL_DEPS_SHARED), so none of them is
# needed to start the game, and none is in the archive.
# Nothing here configures or builds: packaging/build-steamdeck-libs.sh does,
# inside this image's root filesystem, under bubblewrap, with no network.
# build-release.sh --fetch-only builds the image from an empty folder and keeps
# its root filesystem in the cache:
#
#   docker build --platform linux/amd64 -t xenogears-pc-steamdeck -f <this file> <empty folder>
#
# The same compiler for everyone. The base image is named by its digest and
# every package but one comes from one snapshot of Debian's archive (apt's own
# --snapshot, served by snapshot.debian.org for the sources the base image
# lists), so an image built from this recipe next year holds the compiler and
# the libraries it holds now. The exception is ca-certificates, installed first
# from the current archive: the snapshot service speaks only TLS and the base
# image trusts no authority yet. No link table depends on this image.
#
# Network is used only while the image is built (apt from Debian's own archive,
# as the base image lists it; no other source is added and no suite replaced).
# The archived metadata keeps its original expiry date. Skip that check only
# for the pinned snapshot; apt still verifies its signatures and package hashes.

FROM --platform=linux/amd64 debian:trixie@sha256:db311a288aef4e4e0a3c2c1de9a948150774c7a16ac449fc117c899faff8902c

RUN set -eu; \
    grep -Eq '^Components:.*[[:space:]]main([[:space:]]|$)' /etc/apt/sources.list.d/debian.sources; \
    apt-get update; \
    DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends ca-certificates; \
    rm -rf /var/lib/apt/lists/*; \
    apt-get update --snapshot=20261220T000000Z -o Acquire::Check-Valid-Until=false -o APT::Update::Error-Mode=any; \
    DEBIAN_FRONTEND=noninteractive apt-get install --snapshot=20261220T000000Z \
        -o Acquire::Check-Valid-Until=false -y --no-install-recommends \
        gcc libc6-dev binutils cmake ninja-build meson nasm pkg-config xz-utils python3 \
        libpipewire-0.3-dev libpulse-dev libasound2-dev \
        libwayland-dev libdecor-0-dev libxkbcommon-dev libdrm-dev libgbm-dev libegl-dev libgles-dev libgl-dev \
        libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev \
        libdbus-1-dev libibus-1.0-dev libudev-dev liburing-dev libusb-1.0-0-dev; \
    rm -rf /var/lib/apt/lists/*; \
    useradd --no-log-init --create-home --uid 10001 --user-group xgbuild; \
    mkdir -p /work

USER 10001:10001
WORKDIR /tmp
