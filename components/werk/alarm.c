#include <string.h>
#include "werk/alarm.h"
#include "werk/notify.h"

#define ALARM_MAGIC   0x4b4d4c41u  /* "ALMK" */
#define ALARM_VERSION 1
#define CATCHUP_S     600          /* ring alarms missed by up to 10 min */

static werk_alarm_t A[WERK_ALARM_MAX];
/* Volatile bookkeeping, not persisted: the fire time each alarm last
 * rang for (edge trigger), and how far the clock has been scanned. */
static int64_t s_fired_at[WERK_ALARM_MAX];
static int64_t s_checked_until;

static bool valid(int id) { return id >= 0 && id < WERK_ALARM_MAX && A[id].used; }

void werk_alarm_reset(void) {
    memset(A, 0, sizeof A);
    memset(s_fired_at, 0, sizeof s_fired_at);
    s_checked_until = 0;
}

static bool set_fields(werk_alarm_t *a, int hour, int minute, uint8_t days, const char *label) {
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59 || days > WERK_DAYS_ALL) return false;
    a->hour = (uint8_t)hour;
    a->minute = (uint8_t)minute;
    a->days = days;
    werk_utf8_copy(a->label, label ? label : "", sizeof a->label);
    a->snooze_until = 0;
    return true;
}

int werk_alarm_add(int hour, int minute, uint8_t days, const char *label) {
    for (int i = 0; i < WERK_ALARM_MAX; i++) {
        if (A[i].used) continue;
        werk_alarm_t a = { .used = true, .enabled = true };
        if (!set_fields(&a, hour, minute, days, label)) return -1;
        A[i] = a;
        s_fired_at[i] = 0;
        werk_mark_dirty(WERK_SVC_ALARM);
        return i;
    }
    return -1;
}

bool werk_alarm_update(int id, int hour, int minute, uint8_t days, const char *label) {
    if (!valid(id)) return false;
    werk_alarm_t a = A[id];
    if (!set_fields(&a, hour, minute, days, label)) return false;
    a.enabled = true;          /* editing an alarm means you want it */
    A[id] = a;
    s_fired_at[id] = 0;
    werk_mark_dirty(WERK_SVC_ALARM);
    return true;
}

bool werk_alarm_set_enabled(int id, bool enabled) {
    if (!valid(id)) return false;
    if (A[id].enabled != enabled) {
        A[id].enabled = enabled;
        if (!enabled) A[id].snooze_until = 0;
        werk_mark_dirty(WERK_SVC_ALARM);
    }
    return true;
}

bool werk_alarm_remove(int id) {
    if (!valid(id)) return false;
    memset(&A[id], 0, sizeof A[id]);
    s_fired_at[id] = 0;
    werk_mark_dirty(WERK_SVC_ALARM);
    return true;
}

const werk_alarm_t *werk_alarm_get(int id) { return valid(id) ? &A[id] : NULL; }

int werk_alarm_count(void) {
    int n = 0;
    for (int i = 0; i < WERK_ALARM_MAX; i++) n += A[i].used;
    return n;
}

/* Next regular (non-snooze) fire time strictly after `from`. */
static int64_t next_regular(const werk_alarm_t *a, int64_t from) {
    werk_civil_t c;
    werk_civil(from, &c);
    for (int d = 0; d <= 7; d++) {
        int64_t t = (c.daynum + d) * 86400 + a->hour * 3600 + a->minute * 60;
        if (t <= from) continue;
        int wday = (c.wday + d) % 7;
        if (a->days == 0 || (a->days & (1u << wday))) return t;
    }
    return 0;
}

static int64_t next_from(int id, int64_t from) {
    const werk_alarm_t *a = &A[id];
    if (!a->enabled) return 0;
    int64_t t = next_regular(a, from);
    if (a->snooze_until > from && (t == 0 || a->snooze_until < t)) t = a->snooze_until;
    return t;
}

int64_t werk_alarm_next(int id, int64_t now) { return valid(id) ? next_from(id, now) : 0; }

int werk_alarm_next_any(int64_t now, int64_t *at) {
    int best = -1;
    int64_t best_t = 0;
    for (int i = 0; i < WERK_ALARM_MAX; i++) {
        if (!A[i].used) continue;
        int64_t t = next_from(i, now);
        if (t && (best < 0 || t < best_t)) { best = i; best_t = t; }
    }
    if (at) *at = best_t;
    return best;
}

bool werk_alarm_snooze(int id, int64_t now, int minutes) {
    if (!valid(id) || !A[id].enabled) return false;
    if (minutes <= 0) minutes = WERK_SNOOZE_DEFAULT_MIN;
    if (minutes > 60) minutes = 60;
    /* Snooze lands on a whole minute so the per-minute edge trigger sees it. */
    A[id].snooze_until = ((now / 60) + minutes) * 60;
    werk_mark_dirty(WERK_SVC_ALARM);
    return true;
}

bool werk_alarm_dismiss(int id) {
    if (!valid(id)) return false;
    if (A[id].snooze_until) { A[id].snooze_until = 0; werk_mark_dirty(WERK_SVC_ALARM); }
    return true;
}

int werk_alarm_tick(int64_t now) {
    /* First call, clock jumped back, or a long gap: rescan a bounded
     * window instead of ringing everything since 1970. */
    if (s_checked_until == 0 || now < s_checked_until) s_checked_until = (now / 60) * 60 - 1;
    if (now - s_checked_until > CATCHUP_S) s_checked_until = now - CATCHUP_S;

    for (int i = 0; i < WERK_ALARM_MAX; i++) {
        if (!A[i].used || !A[i].enabled) continue;
        int64_t t = next_from(i, s_checked_until);
        if (!t || t > now || t == s_fired_at[i]) continue;
        s_fired_at[i] = t;
        if (t == A[i].snooze_until) A[i].snooze_until = 0;
        else if (A[i].days == 0) A[i].enabled = false;   /* one-shot done */
        werk_mark_dirty(WERK_SVC_ALARM);
        return i;
    }
    s_checked_until = now;
    return -1;
}

size_t werk_alarm_save(uint8_t *buf, size_t cap) {
    return werk_blob_write(buf, cap, ALARM_MAGIC, ALARM_VERSION, A, sizeof A);
}

bool werk_alarm_load(const uint8_t *buf, size_t len) {
    werk_alarm_t tmp[WERK_ALARM_MAX];
    if (!werk_blob_read(buf, len, ALARM_MAGIC, ALARM_VERSION, tmp, sizeof tmp)) return false;
    for (int i = 0; i < WERK_ALARM_MAX; i++) {
        tmp[i].label[WERK_ALARM_LABEL_MAX - 1] = '\0';
        if (tmp[i].hour > 23 || tmp[i].minute > 59 || tmp[i].days > WERK_DAYS_ALL)
            memset(&tmp[i], 0, sizeof tmp[i]);
    }
    memcpy(A, tmp, sizeof A);
    memset(s_fired_at, 0, sizeof s_fired_at);
    s_checked_until = 0;
    return true;
}
