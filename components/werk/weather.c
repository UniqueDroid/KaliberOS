#include <string.h>
#include "werk/weather.h"
#include "werk/notify.h"

#define WEATHER_MAGIC   0x4b525457u  /* "WTRK" */
#define WEATHER_VERSION 1

static werk_weather_t W;

void werk_weather_reset(void) { memset(&W, 0, sizeof W); }

void werk_weather_set(const werk_weather_t *w) {
    if (!w) return;
    werk_weather_t tmp = *w;
    werk_utf8_copy(tmp.city, w->city, sizeof tmp.city);
    if (tmp.ndays > WERK_WEATHER_DAYS) tmp.ndays = WERK_WEATHER_DAYS;
    W = tmp;
    werk_mark_dirty(WERK_SVC_WEATHER);
}

const werk_weather_t *werk_weather(void) { return &W; }

bool werk_weather_valid(int64_t now) {
    return W.updated != 0 && now >= W.updated && now - W.updated <= WERK_WEATHER_STALE_S;
}

/* WMO weather interpretation codes, grouped exactly as esp-watchos's
 * weather_shared_describe() did - same buckets, plus a stable icon key. */
typedef struct { const char *text, *icon; } wmo_t;

static wmo_t classify(int code) {
    switch (code) {
    case 0:                                   return (wmo_t){ "Clear",   "sun" };
    case 1: case 2: case 3:                   return (wmo_t){ "Cloudy",  "cloud" };
    case 45: case 48:                         return (wmo_t){ "Fog",     "fog" };
    case 51: case 53: case 55: case 56: case 57:
                                              return (wmo_t){ "Drizzle", "drizzle" };
    case 61: case 63: case 65: case 66: case 67:
    case 80: case 81: case 82:                return (wmo_t){ "Rain",    "rain" };
    case 71: case 73: case 75: case 77: case 85: case 86:
                                              return (wmo_t){ "Snow",    "snow" };
    case 95: case 96: case 99:                return (wmo_t){ "Storm",   "storm" };
    default:                                  return (wmo_t){ "--",      "none" };
    }
}

const char *werk_weather_describe(int code) { return classify(code).text; }
const char *werk_weather_icon(int code) { return classify(code).icon; }

size_t werk_weather_save(uint8_t *buf, size_t cap) {
    return werk_blob_write(buf, cap, WEATHER_MAGIC, WEATHER_VERSION, &W, sizeof W);
}

bool werk_weather_load(const uint8_t *buf, size_t len) {
    werk_weather_t tmp;
    if (!werk_blob_read(buf, len, WEATHER_MAGIC, WEATHER_VERSION, &tmp, sizeof tmp)) return false;
    tmp.city[WERK_WEATHER_CITY_MAX - 1] = '\0';
    if (tmp.ndays > WERK_WEATHER_DAYS) tmp.ndays = WERK_WEATHER_DAYS;
    W = tmp;
    return true;
}
