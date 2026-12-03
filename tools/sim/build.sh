#!/bin/sh
# Builds the host simulator (tools/sim/sim.c): real engine + jw modules +
# Werk on the desktop. Needs the quickjs submodule:
#   git submodule update --init third_party/quickjs
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
OUT="${OUT:-$ROOT/tools/sim/out}"
mkdir -p "$OUT"
QJS="$ROOT/third_party/quickjs"

if [ ! -f "$OUT/libqjs.a" ]; then
    for f in quickjs libregexp libunicode dtoa; do
        gcc -std=gnu11 -O2 -g -w -D_GNU_SOURCE -c "$QJS/$f.c" -o "$OUT/qjs_$f.o"
    done
    ar rcs "$OUT/libqjs.a" "$OUT"/qjs_*.o
fi

# The C6 board draws JS text with the Lünette (Inter) fonts through the
# gfx font backend, so the simulator links LVGL's font code and the fonts.
LVGL="${LVGL:-$ROOT/../lvgl}"
"$ROOT/tools/sim/build_lvgl.sh"
LU="$ROOT/components/luenette"

gcc -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -O1 -g ${SIM_CFLAGS:-} \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DOW_W=410 -DOW_H=502 -DKB_SIM_LU_TEXT \
    -I "$ROOT/tools/sim/lvgl" -I "$LVGL" -I "$LVGL/src" -I "$LU/kaliber" \
    -I "$ROOT/tools/sim/stub" -I "$ROOT/tools/host_render/stub" \
    -I "$ROOT/components/board_hal/include" -I "$ROOT/components/gfx/include" \
    -I "$ROOT/components/gfx" -I "$ROOT/components/unruh/include" \
    -I "$ROOT/components/werk/include" -I "$QJS" \
    "$ROOT/tools/sim/sim.c" \
    "$ROOT/tools/host_render/png_write.c" \
    "$ROOT/components/unruh/engine_quickjs.c" \
    "$ROOT/components/unruh/modules/js_ui.c" \
    "$ROOT/components/unruh/modules/js_werk.c" \
    "$ROOT/components/gfx/text.c" "$ROOT/components/gfx/draw.c" \
    "$ROOT"/components/werk/*.c \
    "$LU/kaliber/lu_gfx_text.c" "$LU"/ui/fonts/ow_font_*.c \
    "$OUT/libqjs.a" "$OUT/liblvgl.a" -lm -lz -lpthread \
    -o "$OUT/kaliber_sim"
echo "built $OUT/kaliber_sim"
