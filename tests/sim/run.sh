#!/bin/sh
# Runs every simulator script: tests/sim/<app>.sim against
# examples/system/<app>, and tests/sim/oapps/<app>.sim against the
# fixture tests/fixtures/oapps/<app>.oapps after `atelier import-oapps`.
# PNGs land in $OUT (default tests/sim/out).
set -e
cd "$(dirname "$0")/../.."
ROOT="$PWD"
OUT="${OUT:-$ROOT/tests/sim/out}"
mkdir -p "$OUT"
[ -x "$ROOT/tools/sim/out/kaliber_sim" ] || "$ROOT/tools/sim/build.sh" >/dev/null
SIM="$ROOT/tools/sim/out/kaliber_sim"
fail=0
for s in "$ROOT"/tests/sim/*.sim; do
    app=$(basename "$s" .sim)
    if "$SIM" "$ROOT/examples/system/$app" "$s" "$OUT" > "$OUT/$app.log" 2>&1; then
        echo "ok   $app"
    else
        echo "FAIL $app (see $OUT/$app.log)"; fail=1
    fi
done
for s in "$ROOT"/tests/sim/oapps/*.sim; do
    app=$(basename "$s" .sim)
    dir="$OUT/import/$app"
    python3 "$ROOT/tools/atelier/atelier.py" import-oapps \
        "$ROOT/tests/fixtures/oapps/$app.oapps" -o "$dir" > /dev/null
    if "$SIM" "$dir" "$s" "$OUT" > "$OUT/oapps_$app.log" 2>&1; then
        echo "ok   oapps/$app"
    else
        echo "FAIL oapps/$app (see $OUT/oapps_$app.log)"; fail=1
    fi
done
exit $fail
