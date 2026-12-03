#include <stddef.h>
#include <string.h>
#include "werk/settings.h"

#define SETTINGS_MAGIC   0x4b535453u  /* "STSK" */
#define SETTINGS_VERSION 1

static werk_settings_t S;

typedef struct {
    werk_setting_desc_t d;
    size_t              off;
} entry_t;

#define I(k, f, lo, hi) { { k, WERK_SET_INT, lo, hi }, offsetof(werk_settings_t, f) }
#define T(k, f)         { { k, WERK_SET_STR, 0, (int32_t)sizeof(((werk_settings_t *)0)->f) }, offsetof(werk_settings_t, f) }

static const entry_t TABLE[] = {
    I("brightness",       brightness,        5,   100),
    I("screen_timeout",   screen_timeout_s,  5,   300),
    I("aod",              aod_mode,          0,   2),
    I("wake_on_raise",    wake_on_raise,     0,   1),
    I("hour24",           hour24,            0,   1),
    I("metric",           metric,            0,   1),
    I("dnd",              dnd,               0,   1),
    I("dnd_sched",        dnd_sched,         0,   1),
    I("dnd_start",        dnd_start,         0,   1439),
    I("dnd_end",          dnd_end,           0,   1439),
    I("vibration",        vibration,         0,   3),
    I("step_goal",        step_goal,         1000, 50000),
    I("notify_wake",      notify_wake,       0,   1),
    I("utc_offset",       utc_offset_min,    -720, 840),
    T("language",         language),
    T("watchface",        watchface),
    T("pins.0",           pins[0]),
    T("pins.1",           pins[1]),
    T("pins.2",           pins[2]),
};
#define N_TABLE ((int)(sizeof(TABLE) / sizeof(TABLE[0])))

void werk_settings_reset(void) {
    memset(&S, 0, sizeof S);
    S.brightness = 80;
    S.screen_timeout_s = 15;
    S.aod_mode = WERK_AOD_OFF;
    S.wake_on_raise = 1;
    S.hour24 = 1;
    S.metric = 1;
    S.dnd_start = 22 * 60;
    S.dnd_end = 7 * 60;
    S.vibration = 2;
    S.step_goal = 8000;
    S.notify_wake = 1;
    werk_strlcpy(S.language, "en", sizeof S.language);
}

const werk_settings_t *werk_settings(void) { return &S; }

int werk_settings_count(void) { return N_TABLE; }

const werk_setting_desc_t *werk_settings_desc(int i) {
    return (i >= 0 && i < N_TABLE) ? &TABLE[i].d : NULL;
}

static const entry_t *find(const char *key) {
    if (!key) return NULL;
    for (int i = 0; i < N_TABLE; i++) if (strcmp(TABLE[i].d.key, key) == 0) return &TABLE[i];
    return NULL;
}

const werk_setting_desc_t *werk_settings_find(const char *key) {
    const entry_t *e = find(key);
    return e ? &e->d : NULL;
}

bool werk_settings_get_int(const char *key, int32_t *out) {
    const entry_t *e = find(key);
    if (!e || e->d.type != WERK_SET_INT || !out) return false;
    memcpy(out, (const uint8_t *)&S + e->off, sizeof *out);
    return true;
}

bool werk_settings_get_str(const char *key, const char **out) {
    const entry_t *e = find(key);
    if (!e || e->d.type != WERK_SET_STR || !out) return false;
    *out = (const char *)&S + e->off;
    return true;
}

bool werk_settings_set_int(const char *key, int32_t v) {
    const entry_t *e = find(key);
    if (!e || e->d.type != WERK_SET_INT || v < e->d.min || v > e->d.max) return false;
    int32_t *p = (int32_t *)((uint8_t *)&S + e->off);
    if (*p != v) { *p = v; werk_mark_dirty(WERK_SVC_SETTINGS); }
    return true;
}

/* Language tags and package ids: printable ASCII only, no spaces - they
 * end up in paths and NVS keys, never in free text. */
static bool plain_ascii(const char *s) {
    for (; *s; s++) if (*s <= ' ' || *s > '~') return false;
    return true;
}

bool werk_settings_set_str(const char *key, const char *v) {
    const entry_t *e = find(key);
    if (!e || e->d.type != WERK_SET_STR || !v) return false;
    if (strlen(v) >= (size_t)e->d.max || !plain_ascii(v)) return false;
    char *p = (char *)&S + e->off;
    if (strcmp(p, v) != 0) { werk_strlcpy(p, v, (size_t)e->d.max); werk_mark_dirty(WERK_SVC_SETTINGS); }
    return true;
}

int werk_settings_pin_slot(const char *app_id) {
    if (!app_id || !*app_id) return -1;
    for (int i = 0; i < WERK_PIN_SLOTS; i++) if (strcmp(S.pins[i], app_id) == 0) return i;
    return -1;
}

int werk_settings_pin(const char *app_id) {
    if (!app_id || !*app_id || strlen(app_id) >= WERK_ID_MAX || !plain_ascii(app_id)) return -1;
    int have = werk_settings_pin_slot(app_id);
    if (have >= 0) return have;
    for (int i = 0; i < WERK_PIN_SLOTS; i++) {
        if (!S.pins[i][0]) {
            werk_strlcpy(S.pins[i], app_id, WERK_ID_MAX);
            werk_mark_dirty(WERK_SVC_SETTINGS);
            return i;
        }
    }
    return -1;
}

bool werk_settings_unpin(const char *app_id) {
    int i = werk_settings_pin_slot(app_id);
    if (i < 0) return false;
    S.pins[i][0] = '\0';
    werk_mark_dirty(WERK_SVC_SETTINGS);
    return true;
}

bool werk_settings_dnd_active(int64_t now) {
    if (S.dnd) return true;
    if (!S.dnd_sched || S.dnd_start == S.dnd_end) return false;
    werk_civil_t c;
    werk_civil(now, &c);
    int m = c.hour * 60 + c.minute;
    if (S.dnd_start < S.dnd_end) return m >= S.dnd_start && m < S.dnd_end;
    return m >= S.dnd_start || m < S.dnd_end;   /* window wraps midnight */
}

size_t werk_settings_save(uint8_t *buf, size_t cap) {
    return werk_blob_write(buf, cap, SETTINGS_MAGIC, SETTINGS_VERSION, &S, sizeof S);
}

bool werk_settings_load(const uint8_t *buf, size_t len) {
    werk_settings_t tmp;
    if (!werk_blob_read(buf, len, SETTINGS_MAGIC, SETTINGS_VERSION, &tmp, sizeof tmp)) return false;
    /* Re-terminate every string - a blob is input, not trusted memory. */
    tmp.language[WERK_LANG_MAX - 1] = '\0';
    tmp.watchface[WERK_ID_MAX - 1] = '\0';
    for (int i = 0; i < WERK_PIN_SLOTS; i++) tmp.pins[i][WERK_ID_MAX - 1] = '\0';
    /* And re-check every int against its range: an out-of-range value
     * resets to the default instead of reaching a driver. */
    werk_settings_reset();
    werk_settings_t def = S;
    S = tmp;
    for (int i = 0; i < N_TABLE; i++) {
        if (TABLE[i].d.type != WERK_SET_INT) continue;
        int32_t *p = (int32_t *)((uint8_t *)&S + TABLE[i].off);
        if (*p < TABLE[i].d.min || *p > TABLE[i].d.max)
            *p = *(const int32_t *)((const uint8_t *)&def + TABLE[i].off);
    }
    return true;
}
