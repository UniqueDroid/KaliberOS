#!/bin/sh
# Builds the Lünette simulator (tools/sim/lu_sim.c): LVGL watch UI +
# Werk on the PC. Needs LVGL v9.6.0 (see build_lvgl.sh).
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
OUT="${OUT:-$ROOT/tools/sim/out}"
LVGL="${LVGL:-$ROOT/../lvgl}"
"$ROOT/tools/sim/build_lvgl.sh"
LU="$ROOT/components/luenette"
gcc -std=gnu11 -D_GNU_SOURCE -O1 -g -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers \
    -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE -DOW_W=410 -DOW_H=502 \
    -I "$ROOT/tools/sim/lvgl" -I "$LVGL" -I "$LVGL/src" \
    -I "$LU/kaliber" -I "$ROOT/components/werk/include" -I "$ROOT/tools/host_render" \
    -I "$ROOT/tools/host_render/stub" -I "$ROOT/components/board_hal/include" -I "$ROOT/components/gfx/include" \
    "$ROOT/tools/sim/lu_sim.c" "$ROOT/tools/host_render/png_write.c" \
    "$LU"/ui/*.c "$LU"/ui/fonts/*.c "$LU"/apps/*.c "$LU"/apps/builtin/*.c \
    "$LU"/owf/owf.c "$LU"/sys/ow_time.c "$LU"/kaliber/*.c "$LU"/kaliber/fonts/*.c \
    "$ROOT"/components/werk/*.c "$ROOT/components/gfx/draw.c" \
    "$OUT/liblvgl.a" -lm -lz -o "$OUT/lu_sim"
echo "built $OUT/lu_sim"
