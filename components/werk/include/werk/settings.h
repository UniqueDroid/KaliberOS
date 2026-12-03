/**
 * werk/settings — system settings, one table for C and JS.
 *
 * Every setting is a named entry in a static table (key, type, range),
 * so jw.settings.get/set and the Settings Complication never need a
 * per-key binding: adding a setting is one table row plus one struct
 * field. Values outside the range are rejected, not clamped - a bad
 * write from JS is an error the app sees.
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_ID_MAX      64
#define WERK_PIN_SLOTS   3
#define WERK_LANG_MAX    8

typedef enum { WERK_AOD_OFF = 0, WERK_AOD_FACE = 1, WERK_AOD_TIME = 2 } werk_aod_t;

typedef struct {
    int32_t brightness;        /* 5..100 %                                  */
    int32_t screen_timeout_s;  /* 5..300                                    */
    int32_t aod_mode;          /* werk_aod_t                                */
    int32_t wake_on_raise;     /* 0/1                                       */
    int32_t hour24;            /* 0/1                                       */
    int32_t metric;            /* 0/1                                       */
    int32_t dnd;               /* 0/1, manual do-not-disturb                */
    int32_t dnd_sched;         /* 0/1, scheduled window active              */
    int32_t dnd_start;         /* minute of day 0..1439                     */
    int32_t dnd_end;           /* minute of day 0..1439 (may wrap midnight) */
    int32_t vibration;         /* 0..3 strength, 0 = off                    */
    int32_t step_goal;         /* 1000..50000                               */
    int32_t notify_wake;       /* 0/1, light the screen on a notification   */
    int32_t utc_offset_min;    /* -720..840, applied by the launcher        */
    char    language[WERK_LANG_MAX];   /* "en", "de", ...                   */
    char    watchface[WERK_ID_MAX];    /* active face package id, "" = auto */
    char    pins[WERK_PIN_SLOTS][WERK_ID_MAX]; /* apps pinned to the menu   */
} werk_settings_t;

typedef enum { WERK_SET_INT, WERK_SET_STR } werk_set_type_t;

typedef struct {
    const char     *key;
    werk_set_type_t type;
    int32_t         min, max;  /* ints: inclusive range; strings: max = cap */
} werk_setting_desc_t;
/* Who may write is not a per-key property: jw.settings exposes set() only
 * to packages in the kaliber.system.* namespace (unification.md §5). */

void                    werk_settings_reset(void);
const werk_settings_t  *werk_settings(void);

/* Table access, for the JS facade and the Settings app. */
int                        werk_settings_count(void);
const werk_setting_desc_t *werk_settings_desc(int i);
const werk_setting_desc_t *werk_settings_find(const char *key);

bool werk_settings_get_int(const char *key, int32_t *out);
bool werk_settings_get_str(const char *key, const char **out);
/* false: unknown key, wrong type or out of range. Marks dirty on change. */
bool werk_settings_set_int(const char *key, int32_t v);
bool werk_settings_set_str(const char *key, const char *v);

/* Pin slots ("pins.0".."pins.2" in the table); -1 if not pinned / full. */
int  werk_settings_pin(const char *app_id);   /* returns slot or -1 (full)  */
bool werk_settings_unpin(const char *app_id);
int  werk_settings_pin_slot(const char *app_id);

/* Do-not-disturb right now (manual switch or inside the scheduled window). */
bool werk_settings_dnd_active(int64_t now);

size_t werk_settings_save(uint8_t *buf, size_t cap);
bool   werk_settings_load(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
