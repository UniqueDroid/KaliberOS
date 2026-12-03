#include <stdio.h>
#include <string.h>
#include "werk/chrono.h"

/* ------------------------------------------------------------ stopwatch */

static struct {
    bool     running;
    uint64_t start_ms;      /* when the current run segment started     */
    uint64_t accum_ms;      /* elapsed time of all finished segments    */
    uint64_t last_lap_at;   /* elapsed value at the previous lap mark   */
    uint64_t laps[WERK_LAPS_MAX];
    int      nlaps;
} SW;

void werk_sw_reset(void) { memset(&SW, 0, sizeof SW); }

void werk_sw_start(uint64_t now_ms) {
    if (SW.running) return;
    SW.running = true;
    SW.start_ms = now_ms;
}

void werk_sw_stop(uint64_t now_ms) {
    if (!SW.running) return;
    SW.accum_ms += now_ms >= SW.start_ms ? now_ms - SW.start_ms : 0;
    SW.running = false;
}

bool werk_sw_running(void) { return SW.running; }

uint64_t werk_sw_elapsed(uint64_t now_ms) {
    uint64_t e = SW.accum_ms;
    if (SW.running && now_ms >= SW.start_ms) e += now_ms - SW.start_ms;
    return e;
}

int werk_sw_lap(uint64_t now_ms) {
    if (!SW.running || SW.nlaps >= WERK_LAPS_MAX) return -1;
    uint64_t e = werk_sw_elapsed(now_ms);
    SW.laps[SW.nlaps++] = e - SW.last_lap_at;
    SW.last_lap_at = e;
    return SW.nlaps;
}

int      werk_sw_lap_count(void) { return SW.nlaps; }
uint64_t werk_sw_lap_ms(int i) { return (i >= 0 && i < SW.nlaps) ? SW.laps[i] : 0; }

/* --------------------------------------------------------------- timers */

typedef struct {
    werk_timer_state_t state;
    uint64_t duration;
    uint64_t end_ms;        /* RUNNING: absolute monotonic deadline      */
    uint64_t left_ms;       /* PAUSED: what was left                     */
    bool     reported;      /* DONE already returned by werk_timer_tick  */
} timer_t_;

static timer_t_ T[WERK_TIMER_MAX];

static bool tvalid(int id) { return id >= 0 && id < WERK_TIMER_MAX; }

void werk_timer_reset_all(void) { memset(T, 0, sizeof T); }

int werk_timer_start(uint64_t duration_ms, uint64_t now_ms) {
    if (duration_ms == 0 || duration_ms > WERK_TIMER_MAX_MS) return -1;
    /* Reuse a finished slot before giving up - a DONE timer the user has
     * seen is as good as free. */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < WERK_TIMER_MAX; i++) {
            bool ok = pass == 0 ? T[i].state == WERK_TIMER_IDLE
                                : (T[i].state == WERK_TIMER_DONE && T[i].reported);
            if (!ok) continue;
            T[i] = (timer_t_){ WERK_TIMER_RUNNING, duration_ms, now_ms + duration_ms, 0, false };
            return i;
        }
    }
    return -1;
}

bool werk_timer_pause(int id, uint64_t now_ms) {
    if (!tvalid(id) || T[id].state != WERK_TIMER_RUNNING) return false;
    T[id].left_ms = T[id].end_ms > now_ms ? T[id].end_ms - now_ms : 0;
    T[id].state = WERK_TIMER_PAUSED;
    return true;
}

bool werk_timer_resume(int id, uint64_t now_ms) {
    if (!tvalid(id) || T[id].state != WERK_TIMER_PAUSED) return false;
    T[id].end_ms = now_ms + T[id].left_ms;
    T[id].state = WERK_TIMER_RUNNING;
    return true;
}

bool werk_timer_cancel(int id) {
    if (!tvalid(id) || T[id].state == WERK_TIMER_IDLE) return false;
    memset(&T[id], 0, sizeof T[id]);
    return true;
}

werk_timer_state_t werk_timer_state(int id) { return tvalid(id) ? T[id].state : WERK_TIMER_IDLE; }
uint64_t werk_timer_duration(int id) { return tvalid(id) ? T[id].duration : 0; }

uint64_t werk_timer_remaining(int id, uint64_t now_ms) {
    if (!tvalid(id)) return 0;
    switch (T[id].state) {
    case WERK_TIMER_RUNNING: return T[id].end_ms > now_ms ? T[id].end_ms - now_ms : 0;
    case WERK_TIMER_PAUSED:  return T[id].left_ms;
    default:                 return 0;
    }
}

int werk_timer_tick(uint64_t now_ms) {
    for (int i = 0; i < WERK_TIMER_MAX; i++) {
        if (T[i].state == WERK_TIMER_RUNNING && now_ms >= T[i].end_ms) {
            T[i].state = WERK_TIMER_DONE;
            T[i].reported = false;
        }
        if (T[i].state == WERK_TIMER_DONE && !T[i].reported) {
            T[i].reported = true;
            return i;
        }
    }
    return -1;
}

void werk_chrono_format(uint64_t ms, char out[12]) {
    uint64_t s = ms / 1000;
    if (s >= 3600) {
        unsigned h = (unsigned)(s / 3600);
        if (h > 99) h = 99;
        snprintf(out, 12, "%u:%02u:%02u", h, (unsigned)(s / 60 % 60), (unsigned)(s % 60));
    } else {
        snprintf(out, 12, "%02u:%02u.%02u", (unsigned)(s / 60), (unsigned)(s % 60),
                 (unsigned)(ms % 1000 / 10));
    }
}
