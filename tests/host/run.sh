#!/bin/sh
# Host test suite: everything that builds without ESP-IDF.
#   tests/host/run.sh
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
OUT="${OUT:-$ROOT/tests/host/out}"
mkdir -p "$OUT"
CFLAGS="-std=gnu11 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined"

echo "== werk"
gcc $CFLAGS -I "$ROOT/components/werk/include" \
    "$ROOT/tests/host/test_werk.c" "$ROOT"/components/werk/*.c \
    -o "$OUT/test_werk"
"$OUT/test_werk"

if [ -f "$ROOT/tests/host/test_gfx.c" ]; then
    echo "== gfx"
    gcc $CFLAGS -I "$ROOT/tools/host_render/stub" \
        -I "$ROOT/components/board_hal/include" -I "$ROOT/components/gfx/include" \
        -I "$ROOT/components/gfx" \
        "$ROOT/tests/host/test_gfx.c" "$ROOT/components/gfx/text.c" "$ROOT/components/gfx/draw.c" \
        -lm -o "$OUT/test_gfx"
    "$OUT/test_gfx"
fi

echo "== bruecke"
gcc $CFLAGS -I "$ROOT/components/bruecke/include" -I "$ROOT/components/werk/include" \
    "$ROOT/tests/host/test_bruecke.c" "$ROOT"/components/bruecke/proto.c "$ROOT"/components/bruecke/kjson.c \
    "$ROOT"/components/bruecke/msg.c "$ROOT"/components/bruecke/crc32.c "$ROOT"/components/werk/*.c \
    -o "$OUT/test_bruecke"
"$OUT/test_bruecke"
