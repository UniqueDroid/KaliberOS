#include <string.h>
#include "werk/werk.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/chrono.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "werk/i18n.h"

/* ----------------------------------------------------------------- time */

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

/* Howard Hinnant's days_from_civil / civil_from_days - proleptic
 * Gregorian, valid far beyond any watch's lifetime, no libc tz state. */
static int64_t days_from_civil(int64_t y, int m, int d) {
    y -= m <= 2;
    int64_t era = floor_div(y, 400);
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void werk_civil(int64_t now, werk_civil_t *out) {
    int64_t z = floor_div(now, 86400);
    int64_t secs = now - z * 86400;
    out->daynum = z;
    out->hour = (int)(secs / 3600);
    out->minute = (int)((secs % 3600) / 60);
    out->second = (int)(secs % 60);
    int64_t wd = (z + 3) % 7;          /* 1970-01-01 was a Thursday (3) */
    if (wd < 0) wd += 7;
    out->wday = (int)wd;

    z += 719468;
    int64_t era = floor_div(z, 146097);
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    out->day = (int)(doy - (153 * mp + 2) / 5 + 1);
    out->month = (int)(mp < 10 ? mp + 3 : mp - 9);
    out->year = (int)(y + (out->month <= 2));
}

int64_t werk_from_civil(int year, int month, int day, int hour, int minute, int second) {
    return days_from_civil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
}

/* ---------------------------------------------------------------- events */

const char *werk_event_name(werk_event_type_t t) {
    switch (t) {
    case WERK_EV_ALARM:        return "alarm";
    case WERK_EV_TIMER_DONE:   return "timer";
    case WERK_EV_DAY_ROLLOVER: return "day";
    case WERK_EV_GOAL_REACHED: return "goal";
    default:                   return "none";
    }
}

int werk_tick(int64_t now, uint64_t now_ms, werk_event_t *out, int max) {
    int n = 0;
    int id;
    while (n < max && (id = werk_alarm_tick(now)) >= 0)
        out[n++] = (werk_event_t){ WERK_EV_ALARM, id };
    while (n < max && (id = werk_timer_tick(now_ms)) >= 0)
        out[n++] = (werk_event_t){ WERK_EV_TIMER_DONE, id };
    /* Bounded: rollover and goal can both be pending after a long sleep. */
    for (int guard = 0; guard < 4 && n < max; guard++) {
        werk_event_type_t t = werk_health_tick(now);
        if (t == WERK_EV_NONE) break;
        out[n++] = (werk_event_t){ t, 0 };
    }
    return n;
}

void werk_reset_all(void) {
    werk_settings_reset();
    werk_alarm_reset();
    werk_sw_reset();
    werk_timer_reset_all();
    werk_notify_reset();
    werk_health_reset();
    werk_weather_reset();
    werk_i18n_reset();
    werk_clear_dirty();
}

/* ----------------------------------------------------------- persistence */

static uint32_t s_dirty;

uint32_t werk_dirty_mask(void) { return s_dirty; }
void     werk_mark_dirty(werk_service_t s) { s_dirty |= 1u << s; }
void     werk_clear_dirty(void) { s_dirty = 0; }

#define BLOB_HDR 10   /* magic(4) version(2) len(4), little endian */

static void put_u32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
static uint32_t get_u32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

size_t werk_blob_write(uint8_t *buf, size_t cap, uint32_t magic, uint16_t version,
                       const void *payload, size_t len) {
    if (!buf || cap < BLOB_HDR + len) return 0;
    put_u32(buf, magic);
    buf[4] = version & 0xff; buf[5] = version >> 8;
    put_u32(buf + 6, (uint32_t)len);
    memcpy(buf + BLOB_HDR, payload, len);
    return BLOB_HDR + len;
}

bool werk_blob_read(const uint8_t *buf, size_t len, uint32_t magic, uint16_t version,
                    void *payload, size_t payload_len) {
    if (!buf || len != BLOB_HDR + payload_len) return false;
    if (get_u32(buf) != magic) return false;
    if ((uint16_t)(buf[4] | buf[5] << 8) != version) return false;
    if (get_u32(buf + 6) != payload_len) return false;
    memcpy(payload, buf + BLOB_HDR, payload_len);
    return true;
}

void werk_strlcpy(char *dst, const char *src, size_t n) {
    if (!dst || n == 0) return;
    size_t i = 0;
    if (src) for (; i + 1 < n && src[i]; i++) dst[i] = src[i];
    dst[i] = '\0';
}
