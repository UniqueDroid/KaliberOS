#!/bin/sh
# Builds LVGL (v9.6.0, same as the device's managed component) as a
# static library for the host simulator. LVGL source: $LVGL, default
# ../lvgl next to the repo:
#   git clone --depth 1 --branch v9.6.0 https://github.com/lvgl/lvgl.git ../lvgl
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
LVGL="${LVGL:-$ROOT/../lvgl}"
OUT="${OUT:-$ROOT/tools/sim/out}"
mkdir -p "$OUT/lvgl_obj"
[ -f "$OUT/liblvgl.a" ] && [ "$1" != "-f" ] && exit 0
find "$LVGL/src" -name '*.c' | while read -r f; do
    o="$OUT/lvgl_obj/$(echo "$f" | sed "s|$LVGL/src/||; s|/|_|g").o"
    echo "gcc -std=gnu11 -O2 -w -DLV_CONF_INCLUDE_SIMPLE -I$ROOT/tools/sim/lvgl -I$LVGL -c $f -o $o"
done | xargs -P 8 -I{} sh -c '{}'
ar rcs "$OUT/liblvgl.a" "$OUT"/lvgl_obj/*.o
echo "built $OUT/liblvgl.a"
