#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include "esp_log.h"
#include "esp_timer.h"
#include "nvs.h"
#include "board_hal/board.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "werk/i18n.h"
#include "werk_port/werk_port.h"

static const char *TAG = "werk_port";

#define NVS_NS            "werk"
#define HEALTH_PERSIST_US (10LL * 60 * 1000000)  /* step counts: at most every 10 min */

typedef struct {
    const char *key;
    size_t (*save)(uint8_t *, size_t);
    bool   (*load)(const uint8_t *, size_t);
} svc_t;

/* Indexed by werk_service_t. */
static const svc_t SVC[WERK_SVC_COUNT] = {
    [WERK_SVC_SETTINGS] = { "settings", werk_settings_save, werk_settings_load },
    [WERK_SVC_ALARM]    = { "alarm",    werk_alarm_save,    werk_alarm_load },
    [WERK_SVC_NOTIFY]   = { "notify",   werk_notify_save,   werk_notify_load },
    [WERK_SVC_HEALTH]   = { "health",   werk_health_save,   werk_health_load },
    [WERK_SVC_WEATHER]  = { "weather",  werk_weather_save,  werk_weather_load },
};

/* The largest blob (notify: 16 x ~230 B) plus header - heap, never stack
 * (README: task stacks here are single-digit KB). */
#define BLOB_MAX 4096

static int64_t s_last_poll_us = -1000000;
static int64_t s_last_health_save_us;
static int32_t s_applied_offset = INT32_MIN;

/* ------------------------------------------------------------- clocks */

int64_t werk_port_now(void) {
    return (int64_t)time(NULL) + (int64_t)werk_settings()->utc_offset_min * 60;
}

uint64_t werk_port_now_ms(void) { return (uint64_t)(esp_timer_get_time() / 1000); }

/* Keep localtime() users (Cadran providers, jw.sensors Time) on the same
 * clock as Werk: POSIX TZ with the sign inverted ("UTC-01:00" = UTC+1). */
static void apply_tz(void) {
    int32_t off = werk_settings()->utc_offset_min;
    if (off == s_applied_offset) return;
    char tz[24];
    int a = off < 0 ? -off : off;
    snprintf(tz, sizeof tz, "UTC%c%02d:%02d", off > 0 ? '-' : '+', a / 60, a % 60);
    setenv("TZ", tz, 1);
    tzset();
    s_applied_offset = off;
    ESP_LOGI(TAG, "TZ=%s", tz);
}

/* -------------------------------------------------------- persistence */

static void persist(uint32_t mask) {
    if (!mask) return;
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    uint8_t *buf = malloc(BLOB_MAX);
    if (!buf) { nvs_close(h); return; }
    for (int i = 0; i < WERK_SVC_COUNT; i++) {
        if (!(mask & (1u << i)) || !SVC[i].save) continue;
        size_t n = SVC[i].save(buf, BLOB_MAX);
        if (n && nvs_set_blob(h, SVC[i].key, buf, n) != ESP_OK)
            ESP_LOGW(TAG, "persist %s failed", SVC[i].key);
    }
    nvs_commit(h);
    nvs_close(h);
    free(buf);
}

/* A board with a battery-backed RTC restores the clock after power loss
 * (C6: PCF85063). Only when the system clock is clearly unset - a clock
 * that was set during this boot (sync push) wins over the chip. */
static void restore_clock_from_rtc(void) {
    const board_desc_t *b = board_get();
    if (!b->rtc->read || time(NULL) > 1735689600 /* 2025-01-01 */) return;
    int64_t utc;
    if (b->rtc->read(&utc) != ESP_OK) return;
    struct timeval tv = { .tv_sec = (time_t)utc, .tv_usec = 0 };
    settimeofday(&tv, NULL);
    ESP_LOGI(TAG, "clock restored from RTC: %lld", (long long)utc);
}

esp_err_t werk_port_init(void) {
    restore_clock_from_rtc();
    werk_reset_all();
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err == ESP_OK) {
        uint8_t *buf = malloc(BLOB_MAX);
        for (int i = 0; buf && i < WERK_SVC_COUNT; i++) {
            size_t n = BLOB_MAX;
            if (nvs_get_blob(h, SVC[i].key, buf, &n) != ESP_OK) continue;
            /* A blob from an older layout fails its version check and
             * leaves that service at defaults - logged, not fatal. */
            if (!SVC[i].load(buf, n)) ESP_LOGW(TAG, "%s: stored blob rejected, defaults", SVC[i].key);
        }
        free(buf);
        nvs_close(h);
    }
    werk_clear_dirty();
    apply_tz();
    ESP_LOGI(TAG, "up: lang=%s alarms=%d notifications=%d steps=%lu",
             werk_i18n_lang(), werk_alarm_count(), werk_notify_count(),
             (unsigned long)werk_health_today());
    return err;
}

void werk_port_flush(void) {
    persist(werk_dirty_mask());
    werk_clear_dirty();
    s_last_health_save_us = esp_timer_get_time();
}

int werk_port_poll(werk_event_t *out, int max) {
    int64_t now_us = esp_timer_get_time();
    if (now_us - s_last_poll_us < 1000000) return 0;
    s_last_poll_us = now_us;

    const board_desc_t *b = board_get();
    int64_t now = werk_port_now();
    if (b->sensors->step_count) {
        int32_t raw = b->sensors->step_count();
        if (raw >= 0) werk_health_steps(now, (uint32_t)raw);
    }
    int n = werk_tick(now, werk_port_now_ms(), out, max);

    uint32_t dirty = werk_dirty_mask();
    if (dirty & (1u << WERK_SVC_SETTINGS)) apply_tz();
    /* Steps change constantly; everything else rarely. Write health on a
     * slow cadence (or when an event like a day rollover happened), the
     * rest as soon as it changes. */
    uint32_t now_mask = dirty & ~(1u << WERK_SVC_HEALTH);
    if ((dirty & (1u << WERK_SVC_HEALTH)) &&
        (n > 0 || now_us - s_last_health_save_us >= HEALTH_PERSIST_US)) {
        now_mask |= 1u << WERK_SVC_HEALTH;
        s_last_health_save_us = now_us;
    }
    if (now_mask) {
        persist(now_mask);
        /* clear only what was written; health may stay pending */
        werk_clear_dirty();
        if (dirty & ~now_mask) werk_mark_dirty(WERK_SVC_HEALTH);
    }
    return n;
}
