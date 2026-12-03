# Brücke — watch ↔ phone protocol (draft, wave C)

Decided 2026-12-03 (Jan): the phone side is a **new Android app**, not an
extension of the patched DeeFit/openWatchOS APK. Reasons: that APK is
vendor code changed through smali (can't ship under GPL-2.0, hard to
maintain) and tied to the JieLi/M78 transport. What carries over is the
*model* that proved itself in hellowatch3 (`development/js/APP-FORMAT.md`,
openWatchOS `docs/app-store.md`): a phone part per app with a host
allow-list, settings pages generated from `app.json`, short text messages
per app, a store catalogue from the phone.

Status: design only. Nothing below is implemented yet.

## 1. Goals

- One app serves **both** watches: KaliberOS on the C6 now, openWatchOS's
  own firmware on the M78 later. Both already speak the same message model,
  short texts on named channels (`ow_sys_send(channel, text)` in
  openWatchOS `fw/sys/ow_sys.h`, the planned `jw.phone` here); only the
  transport differs.
- The watch never talks to the internet and never holds API keys or
  passwords. The phone does, and only to the hosts an app declares.
- Every message is small and self-describing; a lost connection is normal,
  and both sides keep working on their own (weather shows its last data,
  apps show "phone not connected").

## 2. Layers

```
App layer        channels: hello time notify weather music find camera
                 store install ota settings health app:<id>
Message layer    "<channel> <payload>", UTF-8, up to 4 KB reassembled
Frame layer      header + fragment, sequence numbers, acks for bulk
Transport        KaliberOS: BLE GATT (NimBLE on the C6)
                 openWatchOS (later): its own transport behind the same interface
```

The Android app has a `Transport` interface (`connect`, `send(frame)`,
`onFrame`) with a `GattTransport` for KaliberOS; the M78 gets its own
implementation when its firmware has a phone link. Everything above
the frame layer is shared.

## 3. Transport (KaliberOS)

- The watch is the GATT **server/peripheral**, the phone the central.
- One primary service, three characteristics (UUIDs fixed once the first
  build exists; draft base `4b414c49-4245-5200-0000-00000000000X`, "KALIBER"):

| Characteristic | Properties | Direction | Content |
|---|---|---|---|
| `RX` (…01) | write without response | phone → watch | frames |
| `TX` (…02) | notify | watch → phone | frames |
| `INFO` (…03) | read | phone ← watch | `{"proto":1,"fw":"…","board":"waveshare_c6_amoled","name":"…"}` |

- MTU: the phone requests 247; a frame never exceeds `MTU - 3`.
- Advertising only while not bonded to a phone, or for 2 minutes after the
  user opens "Verbinden" in the settings. A bonded phone reconnects by
  address (no open advertising during normal use).

## 4. Frames

```
byte 0     version (1)
byte 1     flags: bit0 FIRST, bit1 LAST, bit2 ACK_REQ, bit3 ACK, bit4 BULK
byte 2-3   message sequence number (little endian), wraps at 65536
byte 4-5   fragment index
byte 6..   payload fragment
```

- A message is the fragments from FIRST to LAST with the same sequence
  number. Plain messages need no acks: up to 4 KB, in order (GATT already
  delivers in order on one connection).
- Bulk transfers (`install`, `ota`) set BULK and ACK_REQ every 16 fragments;
  the receiver answers with an ACK frame carrying the highest contiguous
  fragment index. Payloads carry a CRC32 over the whole file in the
  closing message. This is how a 200 KB package gets across without
  holding it in RAM: the watch writes each fragment straight to the
  staging file `net_svc`'s `/install` already uses.

## 5. Messages

A message is `"<channel> <payload>"`. System channels carry compact JSON
(the watch already has cJSON in `core`); `app:<id>` carries the app's own
text unchanged, up to 200 bytes (the openWatchOS limit, so `.oapps`
companion scripts work as they are).

| Channel | Direction | Payload | Watch side |
|---|---|---|---|
| `hello` | both | `{"proto":1,"app":"1.0.0","caps":["notify","weather",…]}` | answer with the watch's own caps |
| `time` | phone → watch | `{"utc":1764756000,"offset":60}` | `settimeofday`, RTC write, `utc_offset` setting |
| `notify` | phone → watch | `{"id":"k","app":"Signal","title":"…","body":"…"}` | `werk_notify_post` (DND decides whether to wake the screen) |
| `notify.clear` | both | `{"id":"k"}` | dismiss on the other side too |
| `weather` | phone → watch | `{"city":"Hamburg","t":4.5,"code":61,"hi":7,"lo":1,"hum":80,"days":[[7,1,61],…]}` | `werk_weather_set` |
| `music` | both | phone: `{"title":…,"artist":…,"playing":true,"vol":60}`; watch: `"play"`, `"next"`, `"vol+"` … | Lünette music page |
| `find` | both | `"start"` / `"stop"` | phone rings, or watch vibrates |
| `camera` | watch → phone | `"shutter"` | phone camera app |
| `settings` | both | `{"key":"brightness","value":60}` | `werk_settings_set_*` (system keys only) |
| `health` | watch → phone | `{"day":"2026-12-03","steps":6540,"hr":[…]}` | daily export |
| `store` | both | watch: `"catalog"`, `"get <id>"`; phone: catalogue JSON | Lünette store page (openWatchOS `store.c` model) |
| `install` | phone → watch | bulk: `.comp`, signed for this watch | same check as `net_svc /install` |
| `ota` | phone → watch | bulk: firmware image | ESP-IDF OTA into the inactive slot |
| `install.result` / `ota.result` | watch → phone | `{"ok":true,"id":"…"}` / `{"ok":false,"error":"…"}` | after the bulk transfer |
| `key` | both | phone: `key`; watch: `{"hmac":"<64 hex>"}` | the device key for signing packages, bonded link only |
| `app:<id>` | both | ≤ 200 B app text | `onEvent({type:"message", body})` / `jw.phone.send` |

Unknown channels are ignored (logged), so an older watch and a newer
phone app still talk.

## 6. Security

- **Pairing:** BLE LE Secure Connections, passkey entry with the watch as
  *DisplayOnly*: the watch shows a fresh random six-digit code over
  whatever page is open (Lünette `lv_layer_top`), the user types it on the
  phone. Numeric comparison would need a yes/no on the watch in the middle
  of the stack's pairing callback; passkey needs no input on the watch and
  is just as MITM-safe. `RX` requires an encrypted link
  (`BLE_GATT_CHR_F_WRITE_ENC`), so only a bonded phone can write; bonds
  live in NVS, "Kopplung löschen" on the watch drops them.
- **Packages:** `install` keeps the existing per-device HMAC check
  (`package-signing.md`). The phone gets the device key once, over the
  bonded, encrypted link at pairing, instead of the user typing it off
  the sync screen. A package signed for one watch still installs on no
  other.
- **Apps' internet access:** only in the phone app, only `https`, only to
  the `hosts` in `app.json`, no redirects, 15 s timeout, 64 KB per answer -
  the openWatchOS rules, unchanged.
- **System channels** (`settings`, `install`, `ota`) are the phone app's
  own; an app's companion script can only use `app:<its id>`.

## 7. Watch side (KaliberOS)

- `components/bruecke/`: NimBLE GATT server, frame reassembly, bulk
  receiver into the store's staging file. Runs on the NimBLE host task and
  **never touches Werk or the engine directly**: every finished message
  goes onto the event bus (`EV_BRIDGE`, heap payload), and `js_task` applies
  it - Werk stays single-threaded (unification.md §4).
- `jw.phone` (permission `phone`; `.oapps` `phone.message` maps to it): `send(text)` -> `app:<id>`,
  incoming text as `onEvent({type:"message", body})`, `connected()`. The
  `.oapps` shim's `send()` then maps to it instead of returning `false`.
- Lünette: a "Verbinden" page (pairing code, connected phone, forget),
  `ow_sys_send` / `ow_sys_connected` (`kaliber/ow_sys_kaliber.c`) go through
  the bridge, and the store and music pages come alive.
- RAM: NimBLE needs ~60-70 KB on the C6, about what WiFi takes. The bridge
  and WiFi are not meant to run at the same time; while the bridge is up,
  sync over WiFi stops (to be measured, see the go/no-go numbers in
  `display-regions.md`).

## 8. Phone app

- Kotlin, minSdk 26, no vendor code. Repository: a new one (proposed name
  `UniqueDroid/KaliberLink`), GPL-2.0 like the watch.
- Foreground service holding the connection; reconnect on Bluetooth on.
- `NotificationListenerService` -> `notify`, with a per-app on/off list.
- Weather from Open-Meteo (no key; esp-watchos's geocoding flow moves here)
  -> `weather` every 30 minutes and on connect.
- Companion runtime: one sandboxed WebView per installed app running its
  `CompanionActivity.js` with the openWatchOS functions (`onMessage`,
  `send`, `get`, `set`, `http`, `log`), and settings pages generated from
  `companion.settings`.
- Store: catalogue from a configurable URL (ZeppDrop-style static
  hosting works), package download, signing for the paired watch,
  `install` bulk transfer.

## 9. Milestones

| Step | Content | Done when |
|---|---|---|
| C1 | GATT service, frames, `hello`, `time` | the watch shows the phone's time after connecting |
| C2 | `notify`, `weather` | a phone notification and the Hamburg forecast show in Lünette |
| C3 | `app:<id>` + `jw.phone` + companion runtime | the `nuki` and `boerse` `.oapps` work through the bridge |
| C4 | `install` bulk + store | an app is installed from the phone without WiFi |
| C5 | `ota`, `music`, `find`, `camera`, `health` | firmware update from the phone |

## 10. Status (December 2026)

Watch side implemented on `feature/unification-werk`, **not yet tested on
hardware**:

| Part | Where | Tested |
|---|---|---|
| frames, bulk with ACK/CRC32, JSON, messages → Werk | `components/bruecke/{proto,kjson,msg,crc32}.c` | host, `tests/host/test_bruecke.c` (73 checks) |
| NimBLE GATT server, advertising, passkey pairing, bonds | `components/bruecke/gatt.c` | builds (ESP-IDF 6.0.3, C6) |
| install sink (staging file → `kb_store_install`), OTA sink (`esp_ota_*`) | `gatt.c`, launcher `bridge_bulk()` | builds |
| launcher: time + RTC, apps, find, music, `key`, results | `components/launcher/launcher.c` | builds |
| `jw.phone` + permission `phone`, `.oapps` shim `send()`/`message()` | `unruh/modules/js_phone.c`, `tools/atelier` | sims |
| Lünette: phone page, passkey overlay, find page, music from the phone | `luenette/kaliber/lu_bridge.c` | `tests/lu/phone.lu` |

Memory: static DRAM 264 KB of 452 KB with NimBLE linked in; heap left
for NimBLE + LVGL + QuickJS has to be measured on the device (first
hardware test). WiFi sync (BOOT button) and the bridge run side by side
in this build - if the heap is too tight, the bridge must stop while
sync mode runs.
