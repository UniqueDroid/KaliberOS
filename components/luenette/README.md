# Lünette — the KaliberOS watch UI

LVGL 9.6 interface in the openWatchOS look, on top of KaliberOS's Werk
services. See `docs/concept/unification.md`.

| Folder | Origin | Notes |
|---|---|---|
| `ui/`, `apps/`, `owf/`, `sys/` | openWatchOS `fw/` at commit `f95edaa` (github.com/UniqueDroid/openWatchOS), GPL-2.0 | kept close to the original; KaliberOS edits are marked in comments (Werk-backed stopwatch, timer, alarms, settings; panel size; no app store / MicroQuickJS) |
| `ui/fonts/` | openWatchOS, Inter + Font Awesome 5 Free, SIL OFL 1.1 (`FONTS-LICENSE.txt`) | |
| `kaliber/` | KaliberOS | Werk bridge, built-in watch face, gfx text backend for JS apps, platform layer (`ow_sys_kaliber.c`) |
| `kaliber/fonts/lu_font_time.c` | Inter Display SemiBold 120 px, digits and `:` (lv_font_conv 1.5.2, `--bpp 4 --size 120 -r 0x30-0x3A`), OFL 1.1 (`LICENSE-Inter.txt`) | |
| `kaliber/esp/` | KaliberOS | device port: LVGL display/touch on the HAL, launcher hand-over |

Simulator: `tools/sim/build_lu.sh`, scripts in `tests/lu/` (`tests/lu/run.sh`).
