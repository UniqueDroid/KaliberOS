/**
 * werk/weather — weather cache.
 *
 * Werk never fetches: a producer (net_svc's Open-Meteo fetcher or
 * POST /weather today, the Brücke bridge later) pushes a report in, faces
 * and apps read it. Codes are WMO weather interpretation codes, as
 * Open-Meteo delivers them (esp-watchos's weather_shared, ported).
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_WEATHER_DAYS     5
#define WERK_WEATHER_CITY_MAX 32
#define WERK_WEATHER_STALE_S  (3 * 3600)

typedef struct {
    int16_t temp_c10;          /* current temperature, 1/10 °C              */
    int16_t code;              /* WMO code                                   */
    int16_t hi_c10, lo_c10;    /* today                                      */
    uint8_t humidity;          /* %                                          */
    char    city[WERK_WEATHER_CITY_MAX];
    int64_t updated;           /* local secs, 0 = never                      */
    struct { int16_t hi_c10, lo_c10, code; } days[WERK_WEATHER_DAYS]; /* day 0 = today */
    uint8_t ndays;
} werk_weather_t;

void                  werk_weather_reset(void);
void                  werk_weather_set(const werk_weather_t *w);  /* sets dirty */
const werk_weather_t *werk_weather(void);
bool                  werk_weather_valid(int64_t now);  /* present and not stale */

/* Short English condition ("Clear", "Rain", ...) and a stable icon key
 * ("sun", "cloud", "fog", "drizzle", "rain", "snow", "storm", "none") that
 * faces map to their own glyphs and i18n maps to text. */
const char *werk_weather_describe(int code);
const char *werk_weather_icon(int code);

size_t werk_weather_save(uint8_t *buf, size_t cap);
bool   werk_weather_load(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
