/**
 * werk/alarm — alarm clock (generalizes esp-watchos's single alarm_shared).
 *
 * Day mask bit 0 = Monday .. bit 6 = Sunday (ISO, same as werk_civil).
 * Mask 0 = one-shot: fires at the next matching time, then disables itself.
 * Firing is edge-triggered per minute: werk_alarm_tick() reports an alarm
 * exactly once for the minute it matches, however often it's called.
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_ALARM_MAX       8
#define WERK_ALARM_LABEL_MAX 24
#define WERK_SNOOZE_DEFAULT_MIN 9

#define WERK_DAYS_WEEKDAYS 0x1f
#define WERK_DAYS_WEEKEND  0x60
#define WERK_DAYS_ALL      0x7f

typedef struct {
    bool    used;
    bool    enabled;
    uint8_t hour, minute;
    uint8_t days;                    /* mask, 0 = one-shot                   */
    char    label[WERK_ALARM_LABEL_MAX];
    int64_t snooze_until;            /* 0 = not snoozed; absolute local secs */
} werk_alarm_t;

void werk_alarm_reset(void);

/* Returns the new slot, -1 if full or the time is invalid. */
int  werk_alarm_add(int hour, int minute, uint8_t days, const char *label);
bool werk_alarm_update(int id, int hour, int minute, uint8_t days, const char *label);
bool werk_alarm_set_enabled(int id, bool enabled);
bool werk_alarm_remove(int id);
const werk_alarm_t *werk_alarm_get(int id);   /* NULL if slot unused         */
int  werk_alarm_count(void);

/* Next time (local secs) this alarm will fire after now, 0 if disabled. */
int64_t werk_alarm_next(int id, int64_t now);
/* Soonest enabled alarm overall; returns id or -1, *at = fire time. */
int     werk_alarm_next_any(int64_t now, int64_t *at);

/* Snooze a ringing alarm for `minutes` (0 = default). */
bool werk_alarm_snooze(int id, int64_t now, int minutes);
/* Dismiss: clears snooze; a one-shot alarm stays disabled. */
bool werk_alarm_dismiss(int id);

/* Returns the id of an alarm that starts ringing in this minute, else -1.
 * Call at least once per minute; multiple matches are returned on
 * successive calls within the same minute. */
int werk_alarm_tick(int64_t now);

size_t werk_alarm_save(uint8_t *buf, size_t cap);
bool   werk_alarm_load(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
