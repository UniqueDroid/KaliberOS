#include <string.h>
#include "werk/health.h"
#include "werk/settings.h"

#define HEALTH_MAGIC   0x4b4c5448u  /* "HTLK" */
#define HEALTH_VERSION 1
#define MAX_DELTA      20000       /* one reading can't plausibly add more */

typedef struct {
    int64_t    today;             /* daynum of the current day, 0 = unset  */
    uint32_t   steps;
    uint32_t   hours[24];
    uint32_t   last_raw;
    bool       have_raw;
    bool       goal_reported;
    bool       rollover_pending;
    uint16_t   hr_min, hr_max;    /* today                                 */
    uint16_t   last_hr;
    int64_t    last_hr_ts;
    werk_day_t hist[WERK_HISTORY_DAYS];   /* hist[0] newest                */
} health_t;

static health_t H;

void werk_health_reset(void) { memset(&H, 0, sizeof H); }

static void roll(int64_t now) {
    werk_civil_t c;
    werk_civil(now, &c);
    if (H.today == 0) { H.today = c.daynum; return; }
    if (c.daynum == H.today) return;
    if (c.daynum > H.today) {
        memmove(&H.hist[1], &H.hist[0], sizeof(werk_day_t) * (WERK_HISTORY_DAYS - 1));
        H.hist[0] = (werk_day_t){ H.today, H.steps, H.hr_min, H.hr_max };
        H.rollover_pending = true;
    }
    /* Clock moved backwards: start a fresh day without inventing history. */
    H.today = c.daynum;
    H.steps = 0;
    memset(H.hours, 0, sizeof H.hours);
    H.hr_min = H.hr_max = 0;
    H.goal_reported = false;
    werk_mark_dirty(WERK_SVC_HEALTH);
}

static void add(int64_t now, uint32_t n) {
    if (n == 0) return;
    werk_civil_t c;
    werk_civil(now, &c);
    H.steps += n;
    H.hours[c.hour] += n;
    werk_mark_dirty(WERK_SVC_HEALTH);
}

bool werk_health_steps(int64_t now, uint32_t raw) {
    roll(now);
    uint32_t delta;
    if (!H.have_raw || raw < H.last_raw) delta = raw;   /* boot or sensor reset */
    else delta = raw - H.last_raw;
    H.last_raw = raw;
    H.have_raw = true;
    if (delta > MAX_DELTA) delta = 0;                    /* garbage reading */
    add(now, delta);
    return delta > 0;
}

void werk_health_add_steps(int64_t now, uint32_t steps) {
    roll(now);
    add(now, steps > MAX_DELTA * 5 ? 0 : steps);
}

void werk_health_heart_rate(int64_t now, uint16_t bpm) {
    if (bpm < 25 || bpm > 250) return;   /* outside physiology: sensor noise */
    roll(now);
    H.last_hr = bpm;
    H.last_hr_ts = now;
    if (!H.hr_min || bpm < H.hr_min) H.hr_min = bpm;
    if (bpm > H.hr_max) H.hr_max = bpm;
    werk_mark_dirty(WERK_SVC_HEALTH);
}

uint32_t werk_health_today(void) { return H.steps; }
uint32_t werk_health_hour(int hour) { return (hour >= 0 && hour < 24) ? H.hours[hour] : 0; }
uint16_t werk_health_last_hr(void) { return H.last_hr; }
int64_t  werk_health_last_hr_ts(void) { return H.last_hr_ts; }

const werk_day_t *werk_health_day(int back) {
    if (back < 1 || back > WERK_HISTORY_DAYS || H.today == 0) return NULL;
    for (int i = 0; i < WERK_HISTORY_DAYS; i++)
        if (H.hist[i].daynum && H.hist[i].daynum == H.today - back) return &H.hist[i];
    return NULL;
}

uint32_t werk_health_distance_m(uint32_t steps) { return (uint32_t)((uint64_t)steps * 75 / 100); }
uint32_t werk_health_kcal(uint32_t steps) { return steps / 25; }

werk_event_type_t werk_health_tick(int64_t now) {
    roll(now);
    if (H.rollover_pending) { H.rollover_pending = false; return WERK_EV_DAY_ROLLOVER; }
    int32_t goal = werk_settings()->step_goal;
    if (!H.goal_reported && goal > 0 && H.steps >= (uint32_t)goal) {
        H.goal_reported = true;
        werk_mark_dirty(WERK_SVC_HEALTH);
        return WERK_EV_GOAL_REACHED;
    }
    return WERK_EV_NONE;
}

size_t werk_health_save(uint8_t *buf, size_t cap) {
    return werk_blob_write(buf, cap, HEALTH_MAGIC, HEALTH_VERSION, &H, sizeof H);
}

bool werk_health_load(const uint8_t *buf, size_t len) {
    health_t tmp;
    if (!werk_blob_read(buf, len, HEALTH_MAGIC, HEALTH_VERSION, &tmp, sizeof tmp)) return false;
    H = tmp;
    return true;
}
