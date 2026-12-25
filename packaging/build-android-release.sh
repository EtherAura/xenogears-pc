#!/usr/bin/env bash
# The release's Android APKs from a public port checkout (a tree of the release's tag; it need not be
# a git checkout), signed with the maintainer's key:
#
#   bash packaging/build-android-release.sh --discs DIR --cache DIR --version VERSION --out DIR
#       [--symbols DIR] [--no-start-check | --no-validation]
#
# --discs holds the player's disc images in their Redump folders ("Xenogears (USA) (Disc 1)/...");
# the US and Japanese Disc 1 images are extracted and checked (tools/extract.py --check-image), the
# app carries both regions. --cache keeps the Python environment and the pinned dependencies
# (tools/deps.py) between releases; it is fetched into, with the network. --version is the
# release's version, its tag without the v (packaging/release_version.py: YYYY.MM.N, then
# YYYY.MM.DD.R): the app's versionName. Its versionCode, which grows with every release so
# Android takes each as an update, is release_version.py's android-code: YYYYMMNNN for the first
# form and YYYYMMDDRR for the second.
#
# The signing key comes from the environment, as for tools/build_android.sh --release:
# XG_ANDROID_KEYSTORE, XG_ANDROID_KEY_ALIAS, XG_ANDROID_KEYSTORE_PASSWORD, XG_ANDROID_KEY_PASSWORD.
# Without all four nothing is built (exit 3). Only their names are ever printed.
#
# Needs the Android SDK, NDK, Gradle and a JDK where tools/build_android.sh finds them
# (docs/building.md, Android), and what the PC build needs.
#
# Writes to --out, for each ABI (arm64-v8a: phones and tablets; x86_64: emulators):
#   xenogears-pc-<version>-android-<abi>.apk and its .sha256
# after tools/build_android.sh has run the payload check on every game library, the 16 KB
# alignment check (arm64-v8a) and apksigner verify, and after the APKs were started
# (tools/android_start_check.py: the x86_64 APK on headless emulators, Android 11 (the app's
# minimum), 13 and a current one, as a player's first start and a run per region and engine: each
# library loaded on Android 11, the game itself played to a set vblank on 13 (Vulkan 1.1) and the current one;
# the arm64-v8a APK's Java and manifest must be the x86_64 one's). Every run is made under the
# Khronos validation layer (--validation: the pinned Android build, tools/deps.json
# vulkan-validation-android, fetched into --cache), with synchronisation validation on, and one
# more game run at 4x: an error of the layer's or a synchronisation hazard in the game fails the
# check, each listed by its message id;
# warnings and best practices are reported only. That needs the emulator, KVM and the system images
# the tool names; a failed or impossible start writes nothing to --out. --no-start-check skips it, for a
# build that is not handed out; --no-validation makes the starts without the layer. Both staged
# APKs must verify and yield their signing certificate's SHA-256 digest before the APKs and
# checksums are installed in --out. The digests are printed last, one line per APK.
#
# Keeps each library's symbols in --symbols (default: --cache's android-symbols folder), in a folder
# per version: the APKs' libraries are stripped, and the crash report the app offers after a crash
# gives each frame as a library's build ID and an address in it, which tools/android_symbolize.py
# names from these (its `keep`: about 55 MB for each ABI). Only the newest 25 versions' (SYMBOLS_KEEP)
# are kept. Symbols that could not be kept are reported and do not hold back the APKs.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
die() { echo "build-android-release.sh: $*" >&2; exit 1; }

DISCS= CACHE= VERSION= OUT= SYMBOLS= START_CHECK=1 VALIDATION=1
SYMBOLS_KEEP=25
while [ $# -gt 0 ]; do
    case "$1" in
    --discs) DISCS="$2"; shift ;;
    --cache) CACHE="$2"; shift ;;
    --version) VERSION="$2"; shift ;;
    --out) OUT="$2"; shift ;;
    --symbols) SYMBOLS="$2"; shift ;;
    --no-start-check) START_CHECK=0 ;;
    --no-validation) VALIDATION=0 ;;
    -h | --help) sed -n '2,/^set /p' "$0" | sed '$d; s/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option $1" ;;
    esac
    shift
done
[ -n "$DISCS" ] && [ -n "$CACHE" ] && [ -n "$VERSION" ] && [ -n "$OUT" ] || die "--discs, --cache, --version and --out are all needed"
# The version's rules and its versionCode: packaging/release_version.py, their one definition.
CODE=$(python3 -I "$ROOT/packaging/release_version.py" android-code "$VERSION") \
    || die "--version $VERSION: not a release's version (above)"
missing=()
for name in XG_ANDROID_KEYSTORE XG_ANDROID_KEY_ALIAS XG_ANDROID_KEYSTORE_PASSWORD XG_ANDROID_KEY_PASSWORD; do
    [ -n "${!name:-}" ] || missing+=("$name")
done
if [ ${#missing[@]} -gt 0 ]; then
    echo "build-android-release.sh: no signing key (not set: ${missing[*]}): no APK built" >&2
    exit 3
fi
[ -d "$DISCS" ] || die "--discs $DISCS: not a folder"
mkdir -p "$CACHE" "$OUT"
DISCS="$(cd "$DISCS" && pwd)" CACHE="$(cd "$CACHE" && pwd)" OUT="$(cd "$OUT" && pwd)"
SYMBOLS="${SYMBOLS:-$CACHE/android-symbols}"
mkdir -p "$SYMBOLS"
SYMBOLS="$(cd "$SYMBOLS" && pwd)"
names=()
for abi in arm64-v8a x86_64; do
    names+=("xenogears-pc-$VERSION-android-$abi.apk" "xenogears-pc-$VERSION-android-$abi.apk.sha256")
done
for name in "${names[@]}"; do
    [ ! -e "$OUT/$name" ] || die "--out $OUT already holds $name"
done
cd "$ROOT"

# CVE-2026-133949 affects pip before 26.2.2. Bootstrap with the verified wheel
# before allowing pip to fetch requirements, and keep older cache keys separate.
pip_floor=26.2.2
pip_wheel_sha=fd7f4dfa8190e014013b9f08f3e973f4e4c26ffd179a204895533a7254813a70
pip_wheel_url=https://files.pythonhosted.org/packages/3f/06/3e4420302363fbb71be3c7f35ce042f54bfca330e3e66b3a2e3c4cca579f/pip-26.2.2-py3-none-any.whl
check_pip() {
    local version
    version=$("$1/bin/python" -I -m pip --version) || die "cannot run pip in $1"
    python3 -I -c '
import re
import sys

match = re.fullmatch(r"pip ([0-9]+(?:\.[0-9]+){1,2}) from .+ \(python [0-9.]+\)", sys.argv[1])
if match is None:
    sys.exit(1)
release = tuple(map(int, match[1].split(".")))
floor = tuple(map(int, sys.argv[2].split(".")))
sys.exit((release + (0,) * (3 - len(release))) < floor)
' "$version" "$pip_floor" || die "expected a valid pip >= $pip_floor in $1 (got: $version)"
}

want=$(sha256sum requirements.txt | cut -c1-16)
venv="$CACHE/android-venv-pip$pip_floor-$want"
if [ -e "$venv" ] || [ -L "$venv" ]; then
    check_pip "$venv"
else
    staging=$(mktemp -d "$venv.new.XXXXXXXX")
    trap 'rm -rf -- "$staging"' EXIT
    python3 -m venv "$staging"
    wheel="$staging/${pip_wheel_url##*/}"
    python3 -I -c '
import shutil
import sys
import urllib.request

class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args, **kwargs):
        return None

opener = urllib.request.build_opener(NoRedirect())
with opener.open(sys.argv[1], timeout=60) as response, open(sys.argv[2], "xb") as wheel:
    shutil.copyfileobj(response, wheel)
' "$pip_wheel_url" "$wheel" || die "could not fetch pinned pip wheel"
    printf '%s  %s\n' "$pip_wheel_sha" "${wheel##*/}" |
        (cd "$staging" && sha256sum --check --status) || die "pinned pip wheel failed SHA-256 verification"
    PIP_CONFIG_FILE=/dev/null "$staging/bin/python" -I -m pip --isolated install \
        --disable-pip-version-check --no-index --no-deps "$wheel" || die "pinned pip upgrade failed"
    rm -f -- "$wheel"
    check_pip "$staging"
    "$staging/bin/python" -I -m pip install --disable-pip-version-check -q -r requirements.txt
    mv -T "$staging" "$venv"
    trap - EXIT
fi
ln -sfn "$venv" .venv
PY=.venv/bin/python
"$PY" -I -B tools/deps.py fetch --cache "$CACHE"
# The validation layer the start check runs the game under: a test tool's, fetched by its name only.
if [ "$START_CHECK" = 1 ] && [ "$VALIDATION" = 1 ]; then
    "$PY" -I -B tools/deps.py fetch --cache "$CACHE" vulkan-validation-android
fi
export XG_DEPS_CACHE="$CACHE"

# Both regions' Disc 1, where disc.yaml names it (bin/<Redump folder>/<image>.bin).
declare -A disc1
for region in us jp; do
    image=$(sed -n 's|^image: bin/||p' "config/$region/disc.yaml")
    [ -n "$image" ] || die "config/$region/disc.yaml names no image"
    [ -f "$DISCS/$image" ] || die "no $region disc image: $DISCS/$image"
    "$PY" -B tools/extract.py "$region" --image "$DISCS/$image" --check-image </dev/null
    disc1[$region]="$DISCS/$image"
done
"$PY" -B tools/configure.py us jp </dev/null
"$PY" -B tools/pc_sources.py </dev/null

# --updater: the opt-in update check and install, in every release since the first canonical one
# (port/CMakeLists.txt XG_UPDATER; the INTERNET and REQUEST_INSTALL_PACKAGES permissions)
bash tools/build_android.sh --release --updater --version-name "$VERSION" --version-code "$CODE"

apks=build/android/gradle/app/outputs/apk/release
# Started before anything is written to --out (xg-o1dx): a release's APK once died in its activity's
# onCreate on every device, and every check above looks at files only.
if [ "$START_CHECK" = 1 ]; then
    validation=(--validation)
    if [ "$VALIDATION" = 0 ]; then
        validation=()
        echo "build-android-release.sh: --no-validation: the APKs are started without the validation layer" >&2
    fi
    # --end-with-parent: a time limit on this build may kill this shell alone. The check then stops its emulator and ends.
    "$PY" -B tools/android_start_check.py --end-with-parent "$$" --apk "$apks/app-x86_64-release.apk" \
        --twin "$apks/app-arm64-v8a-release.apk" --disc us="${disc1[us]}" --disc jp="${disc1[jp]}" ${validation[@]+"${validation[@]}"} \
        || die "the APKs did not pass the start check (tools/android_start_check.py above); nothing written to --out"
else
    echo "build-android-release.sh: --no-start-check: the APKs were not started; not for handing out" >&2
fi
# The symbols of exactly the libraries the APKs carry, matched by build ID (unstripped, from jniLibs).
rm -rf -- "${SYMBOLS:?}/$VERSION"
symbols_kept=1
for abi in arm64-v8a x86_64; do
    "$PY" -B tools/android_symbolize.py keep --apk "$apks/app-$abi-release.apk" --libs "build/android/jniLibs/$abi" \
        --into "$SYMBOLS/$VERSION" || symbols_kept=0
done
if [ "$symbols_kept" = 1 ]; then
    "$PY" -B tools/android_symbolize.py prune "$SYMBOLS" --keep "$SYMBOLS_KEEP" \
        || echo "build-android-release.sh: warning: older symbols in $SYMBOLS were not pruned (above)" >&2
else
    rm -rf -- "${SYMBOLS:?}/$VERSION"
    echo "build-android-release.sh: warning: no symbols kept for $VERSION (above); its crash reports' frames stay unnamed" >&2
fi
apksigner="${ANDROID_HOME:-$HOME/Android/sdk}/build-tools/36.1.0/apksigner"
staging=$(mktemp -d "$OUT/.android-release.XXXXXXXX")
trap 'rm -rf -- "$staging"' EXIT
for abi in arm64-v8a x86_64; do
    name="xenogears-pc-$VERSION-android-$abi.apk"
    cp "$apks/app-$abi-release.apk" "$staging/$name"
    (cd "$staging" && sha256sum "$name" > "$name.sha256")
done
summaries=()
for abi in arm64-v8a x86_64; do
    name="xenogears-pc-$VERSION-android-$abi.apk"
    digest=$("$apksigner" verify --print-certs "$staging/$name" | sed -n 's/^Signer #1 certificate SHA-256 digest: //p')
    [ -n "$digest" ] || die "$name: apksigner printed no certificate digest"
    summaries+=("$name: versionName $VERSION, versionCode $CODE, certificate SHA-256 $digest")
done
for name in "${names[@]}"; do
    mv -T -- "$staging/$name" "$OUT/$name"
done
printf '%s\n' "${summaries[@]}"
