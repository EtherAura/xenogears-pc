#!/bin/sh
# Builds build/pc/cdtest/cdtest: port/src/cd with the game's loader
# (src/main/filesystem.c) and nothing else of the port.
set -e
ROOT=$(cd "$(dirname "$0")/../../../.." && pwd)
OUT="$ROOT/build/pc/cdtest"
mkdir -p "$OUT/out"
CC=${CC:-cc}
GAME="-std=gnu89 -nostdinc -fno-builtin -funsigned-char -fwrapv -fno-strict-aliasing -fcommon -fno-pie -w"
DEFS="-DPLATFORM_PC -DVERSION_US -D_LANGUAGE_C"
SDL_CFLAGS=$(pkg-config --cflags sdl3 2>/dev/null || true)
SDL_LIBS=$(pkg-config --libs sdl3 2>/dev/null || echo -lSDL3)
$CC -c -g -O1 $GAME -I"$ROOT/include" $DEFS "$ROOT/src/main/filesystem.c" -o "$OUT/filesystem.o"
# The .chd and .pbp readers' libraries (cd/container.c; port/CMakeLists.txt XG_CHDR_SOURCES), as vendored.
LIBS_OUT="$OUT/libs" && mkdir -p "$LIBS_OUT"
CHDR="$ROOT/port/third_party/libchdr"
for f in "$ROOT/port/third_party/puff/puff.c" "$ROOT/port/third_party/rcheevos/src/rhash/md5.c" \
    "$CHDR"/src/*.c "$CHDR/deps/lzma-26.02/src/LzmaDec.c" \
    "$CHDR/deps/miniz-3.1.2/miniz.c" "$CHDR/deps/zstd-1.6.0/zstddeclib.c"; do
    $CC -c -O2 -w -fno-pie -DMINIZ_NO_ARCHIVE_APIS -DMINIZ_NO_DEFLATE_APIS -DMINIZ_NO_STDIO -DMINIZ_NO_TIME "$f" \
        -o "$LIBS_OUT/$(basename "$f").o"
done
$CC -g -O1 -std=gnu11 -Wall -Wextra -Wno-unused-parameter -fno-pie -no-pie $DEFS -DXG_ROOT="\"$ROOT\"" \
    -I"$ROOT/port/src" -I"$ROOT/include" $SDL_CFLAGS \
    "$ROOT"/port/src/cd/*.c "$ROOT/port/src/cd/test/cdtest.c" "$ROOT/port/src/cd/test/stubs.c" "$ROOT/port/src/cd/test/hwtest.c" \
    "$ROOT/port/src/game/main/retailheap.c" "$ROOT/port/src/system/speedup.c" "$OUT/filesystem.o" "$LIBS_OUT"/*.o \
    $SDL_LIBS -lm -o "$OUT/cdtest"
echo "$OUT/cdtest"
