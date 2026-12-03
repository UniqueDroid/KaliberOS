/**
 * werk/chrono — stopwatch with laps and countdown timers.
 *
 * Works on a monotonic millisecond clock passed in by the caller
 * (esp_timer_get_time()/1000 on device), so a wall-clock change never
 * bends a running stopwatch. Volatile on purpose: nothing here survives
 * a reboot - and on a deep-sleep board (watchy_v3) not a sleep either,
 * since esp_timer restarts at every wake. Keeping it in RTC memory there
 * is wave B (docs/concept/unification.md §8).
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_LAPS_MAX   20
#define WERK_TIMER_MAX  4
#define WERK_TIMER_MAX_MS (24ULL * 3600ULL * 1000ULL)

/* ---- stopwatch */
void     werk_sw_reset(void);
void     werk_sw_start(uint64_t now_ms);
void     werk_sw_stop(uint64_t now_ms);
bool     werk_sw_running(void);
uint64_t werk_sw_elapsed(uint64_t now_ms);
/* Records a lap (split since the previous lap). Returns lap count, -1 if
 * not running or full. */
int      werk_sw_lap(uint64_t now_ms);
int      werk_sw_lap_count(void);
uint64_t werk_sw_lap_ms(int i);   /* duration of lap i, 0 if out of range */

/* ---- countdown timers */
typedef enum { WERK_TIMER_IDLE = 0, WERK_TIMER_RUNNING, WERK_TIMER_PAUSED, WERK_TIMER_DONE } werk_timer_state_t;

void werk_timer_reset_all(void);
/* Starts a countdown in the first free slot; returns slot or -1. */
int  werk_timer_start(uint64_t duration_ms, uint64_t now_ms);
bool werk_timer_pause(int id, uint64_t now_ms);
bool werk_timer_resume(int id, uint64_t now_ms);
bool werk_timer_cancel(int id);
werk_timer_state_t werk_timer_state(int id);
uint64_t werk_timer_remaining(int id, uint64_t now_ms);
uint64_t werk_timer_duration(int id);
/* Returns the id of a timer that finished since the last call, else -1. */
int  werk_timer_tick(uint64_t now_ms);

/* Format helper shared by apps and native screens: "MM:SS.cc" below one
 * hour, "H:MM:SS" above. out needs 12 bytes. */
void werk_chrono_format(uint64_t ms, char out[12]);

#ifdef __cplusplus
}
#endif
