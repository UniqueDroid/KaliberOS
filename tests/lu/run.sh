#!/bin/sh
# Runs the Lünette (LVGL UI) simulator scripts; PNGs in $OUT (tests/lu/out).
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
OUT="${OUT:-$ROOT/tests/lu/out}"
mkdir -p "$OUT"
[ -x "$ROOT/tools/sim/out/lu_sim" ] || "$ROOT/tools/sim/build_lu.sh" >/dev/null
fail=0
for s in "$ROOT"/tests/lu/*.lu; do
    n=$(basename "$s" .lu)
    if "$ROOT/tools/sim/out/lu_sim" "$s" "$OUT" > "$OUT/$n.log" 2>&1; then echo "ok   lu/$n"
    else echo "FAIL lu/$n (see $OUT/$n.log)"; fail=1; fi
done
exit $fail
