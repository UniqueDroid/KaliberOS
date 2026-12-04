# KaliberOS unification concept

One OS, one repository: **KaliberOS** absorbs `esp-watchos` and grows to the
feature set of the `hellowatch3` firmware (openWatchOS on the M78) - the
KaliberOS architecture with the **look of openWatchOS**. The
**Waveshare ESP32-C6-Touch-AMOLED-2.06** (`waveshare_c6_amoled`) is the one
reference board.

**Decisions from Jan, 2026-12-03** (they supersede parts of the first
version of this document and of `docs/design/base-decision.md`):

- **LVGL is used** (9.6) for the watch UI. The UI is taken over from
  openWatchOS `fw/` (`ui/`, `apps/`, `owf/`), bound to KaliberOS as
  **Lünette** (`components/luenette/`).
- **KaliberOS is GPL-2.0** (`LICENSE`), so that code can be used as is.
  The Inter and Font Awesome fonts stay under the SIL OFL 1.1.
- **Watchy v3 is out of the project** (it has its own firmware concept);
  `boards/watchy_v3` is removed, the C6 is the default board. The HAL
  stays, so another board can still be added the same way.

Status: concept + waves A and A2 implemented (branch
`feature/unification-werk`). Decisions marked **[Jan]** are proposals that
need Jan's sign-off before they become final; nothing in this branch merges
to `main`, archives `esp-watchos`, or changes `hellowatch3` on its own.

## 1. Starting point

| Repo | What it is | What it brings |
|---|---|---|
| `KaliberOS` | JS app framework (QuickJS), HAL with two boards, Cadran watchface engine, signed package store, sync endpoint | The architecture: HAL/Core/Unruh, `board_desc_t` caps, permission = existence, bytecode packages, two sleep models |
| `esp-watchos` | Finished-feeling C6 firmware on LVGL + ESP-Brookesia | Daily-use features on the same board: AOD clock, alarm, timer, weather (Open-Meteo), WiFi manager with encrypted credentials, settings web server, network tools, RTC (PCF85063), BLE advertising, boot logo |
| `hellowatch3` | openWatchOS: reverse-engineered/patched M78 firmware + Android companion | The feature *spec* of a complete consumer smartwatch, plus a proven app format (`.oapps`: permissions with stable bit numbers, i18n, phone companion with host allow-list, language packs, pin-to-menu) |

Already decided earlier (`docs/design/base-decision.md`, project chat
2026-09-07): KaliberOS is the base, **no LVGL/Brookesia** — esp-watchos is
ported by *function*, not by code. This concept builds on that.

## 2. Guiding decisions

1. **KaliberOS is the single home.** Everything new lands here. `esp-watchos`
   is archived (decided 2026-12-03; its README points here) and stays
   readable as the reference for the parts §7 still has to port.
2. **C6 AMOLED is the reference board** (410×502 RGB565, touch, always-on,
   no PSRAM). Watchy v3 was dropped (see above).
3. **hellowatch3 is a spec, not a code donor.** The JieLi/pi32v2 code doesn't
   run on an ESP32. What carries over: the feature list (§3), the app format
   ideas (§5), the companion message model (§6), the language-pack model.
4. **Services are C, the system UI is Lünette.** Every system feature is a
   board-neutral C service (`components/werk/`, host-testable, no ESP-IDF);
   the system screens are Lünette's LVGL pages (from openWatchOS), and the
   same service also backs the `jw.*` modules for JS Complications and the
   Cadran providers - one source, several facades (`js-api.md` §4a). The
   JS versions in `examples/system/` stay as `jw.*` reference apps.
5. **Capabilities, not promises.** Hardware the reference board lacks (heart
   rate, SpO2, vibration motor) gets an API that reports *unavailable*,
   never fake data — same rule as `battery_mv()` today.

## 3. Feature matrix

Legend: ✅ exists · 🟡 partial · ❌ missing · — not applicable.
"Wave" is where this concept schedules it (§8).

| Feature | openWatchOS (M78) | esp-watchos | KaliberOS before | Target | Wave |
|---|---|---|---|---|---|
| Watchface, minute render | ✅ 6 slots | ✅ AOD clock | ✅ Cadran | Cadran + face.bin cache | B |
| Always-on display | ✅ 3 modes | ✅ | ❌ | AOD mode via brightness + reduced face | B |
| Watchface select / store / editor | ✅ | ❌ | ❌ | menu + store + host editor | B/C |
| App list / app center | ✅ | ✅ Brookesia | 🟡 placeholder | native list menu | B |
| Pin app to main menu | ✅ 3 slots | ❌ | ❌ | `werk/settings` pin slots | B |
| Settings (brightness, wake, DND, language, units) | ✅ | ✅ | ❌ | `werk/settings` + Settings app | **A** |
| Time sync, RTC across power-off | ✅ via phone | ✅ PCF85063 | ❌ (C6) | PCF85063 in HAL | **A** |
| Alarms (repeat, snooze) | ✅ | 🟡 one alarm | ❌ | `werk/alarm` (8 alarms) | **A** |
| Stopwatch / countdown / multi-timer | ✅ | 🟡 countdown | ❌ | `werk/chrono` | **A** |
| Notifications (list, unread, DND) | ✅ via phone | ❌ | ❌ | `werk/notify` + bridge feed | **A** (store) / C (BLE) |
| Steps, daily goal, history | ✅ | ❌ | 🟡 provider only | QMI8658 pedometer + `werk/health` | **A** |
| Heart rate, SpO2, sleep | ✅ | ❌ | ❌ | API + capability (no sensor on C6) | D |
| Weather | ✅ via phone | ✅ Open-Meteo | ❌ | `werk/weather` cache, fed by WiFi or bridge | **A** (cache) / C |
| Language packs / i18n | ✅ 16 langs, packs | ❌ | ❌ | `werk/i18n` + `type: language` packages | **A** |
| JS apps, signed install | ✅ `.oapps` | ❌ | ✅ `.comp` | `.comp` + `.oapps` import | **A** |
| Phone companion (BLE, per-app messages, HTTP proxy) | ✅ | 🟡 BLE adv only | ❌ | Brücke protocol over NimBLE | C |
| WiFi manager, encrypted credentials | — | ✅ | 🟡 SoftAP only | port `wifi_shared` → STA mode + creds | C |
| Settings web server | — | ✅ | 🟡 `/install`,`/time` | extend `net_svc` | C |
| Network tools (WiFi analyzer, scanner, ports) | — | ✅ | ❌ | `jw.net` + Complications | C |
| Music control, find phone, camera remote | ✅ | ❌ | ❌ | Brücke commands | C |
| Voice memo, noise meter | ✅ | ❌ | ❌ | ES8311 mic, `jw.audio` | D |
| Sports modes, activity log | ✅ | ❌ | ❌ | `werk/health` sessions | D |
| Calculator, calendar, flashlight, games | ✅ | 🟡 Flappy | ❌ | plain Complications | B |
| Firmware OTA | ✅ DFU | ❌ | ❌ | ESP-IDF OTA via `net_svc` / bridge | C |
| Boot logo | ✅ | ✅ | ❌ | port esp-watchos logo, RGB565 RLE | B |

## 4. Architecture

```
Lünette (LVGL 9.6)       watch face, app list, control centre, activity, notifications,
                         built-in apps - openWatchOS look (components/luenette)
Complications (JS)       user apps + .oapps imports + jw.* reference apps (examples/system)
───────────────────────
jw.* modules             jw.ui  jw.sensors  jw.device  jw.alarm  jw.chrono  jw.notify
                         jw.health  jw.settings  jw.weather  jw.i18n   (unruh/modules)
Cadran providers         time.* date.* battery.* steps.* (from Werk); notify.*, weather.* planned
───────────────────────
Launcher                 WATCHFACE / MENU / APP state machine, system dispatch
Werk (services)  NEW     settings  alarm  chrono  notify  health  weather  i18n
                         pure C, clock-injected, persistence through a blob callback
Brücke (bridge)  PLANNED companion protocol (BLE GATT) feeding Werk
Core                     event bus, power, store, net_svc
HAL                      board_desc_t: display input power sensors vibrator rtc(NEW)
ESP-IDF / FreeRTOS
```

**Werk rules** (they are what makes it host-testable):

- No ESP-IDF include, no global clock reads: every call that depends on time
  takes `now` (Unix seconds, local time) as a parameter.
- No file I/O inside: each service serializes to/from a byte blob
  (`*_save()` / `*_load()`), the launcher persists the blob in NVS/littlefs.
- No threads: called from `js_task` only, same contract as the engine.
- Fixed-size storage, no `malloc` in steady state (task-stack rule from the
  README applies).

**Event flow.** The launcher calls `kb_werk_tick(now)` once per second
(always-on) or on every wake (deep sleep). The tick returns due events —
alarm fired, countdown finished, day rollover — which are posted to the
bus as `EV_WERK` and surface to the active app as `onEvent` JSON
(`{type:"alarm", id:3}`) and to the system as a full-screen overlay.

## 5. App model

`.comp` stays the native package (signed bytecode). The manifest grows by
the openWatchOS fields that proved themselves:

```json
{
  "id": "de.jan.stopwatch", "version": "1.0.0", "type": "app", "abi": 1,
  "name": "Stopwatch",
  "permissions": ["chrono", "device"],
  "include": ["../_kit/kit.js"]
}
```

`include` is build-time only: atelier concatenates those files in front of
`app.js` before compiling (shared UI code without a runtime module system).

New permission names (each gates exactly one `jw.*` module, "permission =
existence"): `alarm`, `chrono`, `notify`, `health`, `settings`, `weather`.
`settings` grants *read* access; write access to system settings is only
granted to packages in the reserved `kaliber.system.*` namespace.

Security note on that namespace: a package only installs if it was signed
with the device's own key at push time (`package-signing.md`), so today
"may use `kaliber.system.*`" means "was pushed by whoever holds this
watch's key" - fine for one owner, not for a public store. Real provenance
(package-signing.md §5) is what should gate the namespace once
third-party packages exist.
App strings stay in the app: `jw.i18n.pick({en: {...}, de: {...}})` returns
the table for the device language (`werk/settings`), falling back to `en`;
system strings (day names, button labels) come from `jw.i18n.sys(key)`.

**`.oapps` import.** `atelier import-oapps foo.oapps` converts an
openWatchOS app into a Complication: `app.json` → manifest (permission
names mapped, unknown ones rejected), `app.js` wrapped with a small
compatibility prelude (`tools/atelier/oapps_shim.js`) that provides
`fillRect`, `drawText`, `time`, `setTimer`, `vibrate`, `save`/`load`, `t`
on top of `jw.*` and scales the 368×448 coordinate space to the panel.
Companion parts are kept in the package but stay inert until Brücke exists.
Language packs (`type: language`) map to `werk/i18n` system strings.

## 6. Brücke — the companion bridge (wave C)

Protocol: [`bruecke-protocol.md`](bruecke-protocol.md) (as implemented;
its §10 has the status). Decided 2026-12-03: a **new Android app**,
[KaliberLink](https://github.com/UniqueDroid/KaliberLink), speaks it (not the patched openWatchOS
APK); it is meant to serve openWatchOS's own M78 firmware later too.

Modeled on openWatchOS's proven split: the watch never holds API keys or
talks to the internet for an app; the phone does, under a per-app host
allow-list.

- Transport: one NimBLE GATT service (RX write, TX notify, INFO read),
  frames with sequence/fragment numbers, bulk transfers with ACK every 16
  fragments and CRC32 - `components/bruecke`.
- Channels: `time`, `notify`/`notify.clear` (→ `werk/notify`), `weather`
  (→ `werk/weather`), `music`, `find`, `app:<id>` (that app's `onEvent`,
  `jw.phone`), `install` (same HMAC check as `net_svc`), `ota`, `key`,
  `health`.
- Phone side: a new app (decided, see `bruecke-protocol.md` §8); the
  patched DeeFit APK stays with hellowatch3 for the stock M78 firmware.

Until then, WiFi can cover the same ground: `net_svc` gets `POST /notify`
and `POST /weather` next to `/install` and `/time` (wave C). Those handlers
run on the HTTP task, so they hand their data to `js_task` through the
event bus instead of calling Werk directly - Werk is single-threaded by
contract. Today the host simulator (`tools/sim`) feeds notifications and
weather into the real Werk code.

## 7. esp-watchos migration map

| esp-watchos | Goes to | How |
|---|---|---|
| `rtc_shared` (PCF85063) | `board_hal/boards/waveshare_c6_amoled` `rtc_ops_t` | re-implemented on the existing I²C master bus, no component dependency |
| `alarm_shared` | `werk/alarm` | generalized: 8 alarms, weekday mask, snooze |
| `timer_shared` | `werk/chrono` | countdown + stopwatch with laps |
| `weather_shared` (Open-Meteo, WMO codes) | `werk/weather` (cache, WMO text) + `net_svc` fetcher (wave C) | WMO code table ported 1:1 |
| `battery_shared` | already covered by AXP2101 in `board.c` | — |
| `display_shared` (brightness, AOD) | `werk/settings` + `display_ops_t.set_brightness` | wave B |
| `wifi_shared` (scan, connect, AES creds) | `net_svc` STA mode | wave C, keep the MAC-derived-key caveat from its README |
| `webserver_shared` (Basic Auth settings UI) | `net_svc` | wave C |
| `bt_shared` (NimBLE adv) | Brücke | wave C |
| `homescreen_shared`, `brookesia_core` | dropped | replaced by Lünette (LVGL, openWatchOS look) |
| Apps: Timer, Settings | `examples/system/timer`, `settings` | **wave A** |
| Apps: WiFi Analyzer, Signal Tracker, Network Scanner, Port Checker, WiFi Connect | Complications on `jw.net` | wave C |
| App: Flappy | Complication | wave B (needs `jw.ui` rect primitives — done in A) |
| `main/assets/boot_logo.c` | `gfx` RLE image | wave B |
| `Schematic/` PDF | stays referenced, not copied (binary) | — |

## 8. Waves

**A — Werk foundation (this branch).**
`components/werk` with seven services and host tests; colored drawing
primitives in `gfx` + `jw.ui` (fill, rect, circle, color, text width);
seven `jw.*` modules + manifest permissions; HAL `rtc_ops_t` with PCF85063
and QMI8658 pedometer on the C6; system Complications (stopwatch, timer,
alarms, notifications, activity, weather, settings); `atelier
import-oapps`; a host simulator that runs Complications through real
QuickJS and renders PNGs.

**B — System UI.** Real list menu with app/watchface selection and
uninstall (`base-system.md` §4), launcher integration of `kb_werk_tick`
and the alarm overlay, AOD, brightness control, face.bin cache, pinning,
boot logo, simple games/tools.

**C — Connectivity.** Brücke over BLE, `net_svc` STA mode with stored
credentials, `/notify` `/weather`, Open-Meteo fetch, OTA, network tool apps.

**D — Sensors & media.** Mic via ES8311 (noise, voice memo), activity
sessions, HR/SpO2 API ready for a board that has the sensor.

## 9. Wave A — what this branch delivers, and how it was checked

| Part | Where | Checked by |
|---|---|---|
| Werk: settings, alarm, chrono, notify, health, weather, i18n | `components/werk/` | `tests/host/run.sh` (195 checks, ASan/UBSan) |
| Colored shapes, text width, color ink | `components/gfx/draw.c`, `gfx_px.h` | `tests/host/test_gfx.c`; existing host_render PNGs byte-identical |
| `jw.ui` color/fill/rect/circle/arc/line/textWidth, text options | `unruh/modules/js_ui.c` | simulator |
| JS timers (`setTimeout`/`setInterval`, budgeted) | `unruh/engine_quickjs.c` | simulator (stopwatch, timer) |
| `jw.alarm/chrono/notify/health/settings/weather/i18n/clock` | `unruh/modules/js_werk.c` | simulator |
| Manifest permissions, launcher wiring, tap/swipe to apps, Werk tick + NVS | `core/app_store.c`, `launcher/launcher.c`, `components/werk_port/` | ESP-IDF 6.0.3 build, both boards - **not on hardware** |
| PCF85063 RTC, QMI8658 pedometer | `boards/waveshare_c6_amoled/board.c` | ESP-IDF build - **datasheet-based, not on hardware** |
| Steps provider/sensor from Werk (one source) | `cadran/providers.c`, `js_sensors.c` | host_render |
| Seven system Complications + shared KIT | `examples/system/` | `tests/sim/run.sh` (scripted taps, `expect`, PNGs) |
| `.oapps` import + compatibility shim | `tools/atelier/` | fixture app through the simulator; Jan's `uhr`, `hallo`, `sokoban`, `nuki` import, `uhr`/`sokoban` run |
| Host simulator | `tools/sim/` | itself |

Hardware checklist for the C6 before merging (A and A2): `luenette: up`
in the log and the watch face on the panel; swipes reach apps, control
centre, activity and notifications; taps in the app list open the
built-in apps; brightness slider changes the panel; a Complication from
"Meine Apps" starts and swipe right comes back to the UI. Boot log also shows
`imu: QMI8658 at 0x..` and `rtc: PCF85063 time ...`; steps count up while
walking; time survives a full power-off after one `atelier push`; the
system apps react to taps where they are drawn; an alarm buzzes (no motor
on the C6 - check the `werk: alarm` log line instead).

### Wave A2 - Lünette (LVGL UI)

| Part | Where | Checked by |
|---|---|---|
| openWatchOS UI (tiles, list, control centre, activity rings, notifications, stopwatch, timer, alarms, weather, pulse, music, lamp, settings) | `components/luenette/ui`, `apps` | `tests/lu/run.sh` (scripted finger, PNGs) |
| Bound to Werk: stopwatch, timer, alarms, settings, notifications, weather, steps | `components/luenette/kaliber/lu_bridge.c`, edited builtin apps | `tests/lu/werk.lu` (alarm rings over an open app, snooze, JS-started countdown ends in the timer page) |
| Built-in KaliberOS watch face (Inter 120 px digits) | `kaliber/lu_face.c` | simulator |
| "Meine Apps": installed Complications, pin to the list, start via the launcher | `lu_bridge.c`, `launcher.c` | simulator (hooks), ESP-IDF build |
| Real fonts in JS Complications (jw.ui named sizes -> Inter, antialiased into the stripes) | `gfx` font backend, `kaliber/lu_gfx_text.c` | `tests/sim/run.sh` PNGs |
| LVGL display/touch port, brightness, launcher hand-over UI <-> JS app | `kaliber/esp/lu_port_esp.c`, `board.c`, `launcher.c` | ESP-IDF 6.0.3 build - **not on hardware** |

Firmware image: 2.10 MB at the time of wave A2.

### Wave C - Brücke and KaliberLink

| Part | Where | Checked by |
|---|---|---|
| Brücke watch side: frames, bulk, messages → Werk | `components/bruecke` | `tests/host/test_bruecke.c` |
| NimBLE GATT, passkey pairing, install/OTA sinks, launcher routing | `bruecke/gatt.c`, `launcher.c` | ESP-IDF build - **not on hardware** |
| `jw.phone`, `.oapps` `send()`/`message()` | `unruh/modules/js_phone.c`, `tools/atelier` | sims |
| Lünette phone page, passkey, find, music from the phone | `luenette/kaliber/lu_bridge.c` | `tests/lu/phone.lu` |
| `atelier pack` puts a companion script into the `.comp` | `tools/atelier/atelier.py` | `nuki` import + pack |
| KaliberLink (Android) | `UniqueDroid/KaliberLink` | unit tests (frames, bulk with loss, signature = `atelier push`), APK build |

2026-12-04 (Jan, first look at the device): the WiFi sync mode is
removed completely (`components/net_svc`, `atelier push`, the sync
screen) - KaliberLink does its job. BOOT is now "one step back", PWR
"watch face". Boards declare `caps.has_heart_rate`; without it (the C6)
there is no pulse app, the activity's third ring is the distance and the
face's second tile the temperature.

Partitions (decided 2026-12-03): two 4 MB app slots, 6 MB apps
(`partitions.csv`). The first flash of this layout needs
`idf.py erase-flash`; installed apps are pushed again. Image with NimBLE:
2.47 MB of 4 MB (38 % left). Static DRAM 264 KB of 452 KB - the heap left
for NimBLE, LVGL and QuickJS together is the first number to read off the
device.

## 10. Open decisions for Jan

0. ~~Enlarge the app partitions?~~ Yes, 2 × 4 MB (2026-12-03).
1. ~~Archive `esp-watchos`?~~ Yes (2026-12-03).
2. ~~Brücke phone side?~~ New app, `bruecke-protocol.md` (2026-12-03).
3. Merge order: this branch to `main` after review on the C6 (the board
   code is written against datasheets and needs a hardware check).
4. Reserved system namespace `kaliber.system.*` for apps that may write
   settings — fine, or rather a per-app `settings.write` permission?
