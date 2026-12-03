/**
 * Werk — KaliberOS system services (docs/concept/unification.md §4).
 *
 * The gear train between the HAL and the faces/apps: settings, alarms,
 * stopwatch/timers, notifications, activity, weather, system strings.
 *
 * Rules that keep every service host-testable (tests/host/):
 *   - no ESP-IDF include anywhere under components/werk/
 *   - no clock reads: time comes in as parameters (local Unix seconds for
 *     wall-clock things, a monotonic millisecond counter for chrono)
 *   - no file I/O: each service serializes to a byte blob, the caller
 *     (launcher) decides where it lives (NVS/littlefs)
 *   - no threads: js_task only, same contract as the engine
 *   - fixed-size state, no malloc
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ----------------------------------------------------------------- time */

/* Civil date/time from local Unix seconds. wday: 0 = Monday .. 6 = Sunday
 * (ISO order, same as openWatchOS's time() and the alarm day mask). */
typedef struct {
    int year, month, day;      /* month 1..12, day 1..31 */
    int hour, minute, second;
    int wday;
    int64_t daynum;            /* days since 1970-01-01 */
} werk_civil_t;

void    werk_civil(int64_t now, werk_civil_t *out);
int64_t werk_from_civil(int year, int month, int day, int hour, int minute, int second);

/* ---------------------------------------------------------------- events */

typedef enum {
    WERK_EV_NONE = 0,
    WERK_EV_ALARM,         /* id = alarm slot                               */
    WERK_EV_TIMER_DONE,    /* id = countdown slot                           */
    WERK_EV_DAY_ROLLOVER,  /* id = 0; activity counters moved to history    */
    WERK_EV_GOAL_REACHED,  /* id = 0; today's step goal reached             */
} werk_event_type_t;

typedef struct {
    werk_event_type_t type;
    int               id;
} werk_event_t;

/* Name used in the JSON delivered to an app's onEvent ("alarm", ...). */
const char *werk_event_name(werk_event_type_t t);

/* One step of the whole gear train. Call at least once per second on an
 * always-on board, on every wake on a deep-sleep board. Fills up to max
 * events, returns how many. now = local Unix seconds, now_ms = monotonic. */
int werk_tick(int64_t now, uint64_t now_ms, werk_event_t *out, int max);

/* Reset every service to defaults (first boot / tests). */
void werk_reset_all(void);

/* ----------------------------------------------------------- persistence */

/* Which services changed since the last werk_clear_dirty() - the caller
 * persists only those blobs. One bit per werk_service_t. */
typedef enum {
    WERK_SVC_SETTINGS = 0,
    WERK_SVC_ALARM,
    WERK_SVC_NOTIFY,
    WERK_SVC_HEALTH,
    WERK_SVC_WEATHER,
    WERK_SVC_COUNT,         /* chrono is deliberately volatile, i18n packs  */
} werk_service_t;           /* are installed packages, not state             */

uint32_t werk_dirty_mask(void);
void     werk_mark_dirty(werk_service_t s);
void     werk_clear_dirty(void);

/* Generic blob framing shared by every service: 4-byte magic, version,
 * payload size, then payload. Load rejects anything that doesn't match
 * exactly (a layout change bumps the version and falls back to defaults
 * - never a half-read struct). */
size_t werk_blob_write(uint8_t *buf, size_t cap, uint32_t magic, uint16_t version,
                       const void *payload, size_t len);
bool   werk_blob_read(const uint8_t *buf, size_t len, uint32_t magic, uint16_t version,
                      void *payload, size_t payload_len);

/* Bounded string copy that always terminates (and never reads past n). */
void werk_strlcpy(char *dst, const char *src, size_t n);

#ifdef __cplusplus
}
#endif
