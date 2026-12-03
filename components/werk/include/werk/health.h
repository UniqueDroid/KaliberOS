/**
 * werk/health — daily activity bookkeeping.
 *
 * The pedometer (QMI8658 on the C6, BMA423 on Watchy) delivers a raw
 * counter that only ever grows - until the sensor or the chip resets.
 * werk_health_steps() turns that into "steps today" with hourly buckets
 * and a 7-day history: positive deltas are added, a counter that went
 * backwards is treated as a sensor reset (its new value is the delta),
 * and the local midnight rolls today into history.
 *
 * Heart rate has an API but no sensor on the reference board - values
 * only arrive if a board (or the bridge) feeds them; nothing here
 * invents data (docs/concept/unification.md §2.5).
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_HISTORY_DAYS 7

typedef struct {
    int64_t  daynum;            /* werk_civil().daynum, 0 = empty            */
    uint32_t steps;
    uint16_t hr_min, hr_max;    /* 0 = no reading that day                   */
} werk_day_t;

void     werk_health_reset(void);

/* Feed a raw pedometer reading. Returns true if today's total changed. */
bool     werk_health_steps(int64_t now, uint32_t raw_counter);
/* Add steps directly (e.g. bridge import); same rollover handling. */
void     werk_health_add_steps(int64_t now, uint32_t steps);
void     werk_health_heart_rate(int64_t now, uint16_t bpm);

uint32_t werk_health_today(void);
uint32_t werk_health_hour(int hour);            /* 0..23 of today          */
uint16_t werk_health_last_hr(void);             /* 0 = none                */
int64_t  werk_health_last_hr_ts(void);
/* back = 1 is yesterday .. WERK_HISTORY_DAYS. NULL if no data. */
const werk_day_t *werk_health_day(int back);

/* Distance/energy estimates from steps (stride from settings-free
 * defaults: 0.75 m, 0.04 kcal/step) - estimates, labeled as such in UI. */
uint32_t werk_health_distance_m(uint32_t steps);
uint32_t werk_health_kcal(uint32_t steps);

/* Day rollover / goal detection for werk_tick(). Returns a WERK_EV_* or
 * WERK_EV_NONE. Call with the current time; idempotent per event. */
werk_event_type_t werk_health_tick(int64_t now);

size_t werk_health_save(uint8_t *buf, size_t cap);
bool   werk_health_load(const uint8_t *buf, size_t len);

#ifdef __cplusplus
}
#endif
