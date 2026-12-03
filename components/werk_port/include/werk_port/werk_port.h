/**
 * werk_port — runs components/werk on the device (docs/concept/
 * unification.md §4 "Event flow").
 *
 * Owns the three things Werk deliberately doesn't: real clocks
 * (werk/port.h), persistence (one NVS blob per service), and feeding the
 * board's pedometer into werk/health. js_task-only, like Werk itself.
 */
#pragma once

#include "esp_err.h"
#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Load every service from NVS (defaults where nothing valid is stored)
 * and apply the stored UTC offset to the C library's TZ. Call once from
 * js_task before anything renders. */
esp_err_t werk_port_init(void);

/* One gear-train step: pedometer -> health, werk_tick(), persist what
 * changed. Returns the number of events written to out. Cheap enough to
 * call on every loop iteration; internally rate-limited to once per
 * second. */
int werk_port_poll(werk_event_t *out, int max);

/* Persist every dirty service now (before deep sleep / reboot). */
void werk_port_flush(void);

#ifdef __cplusplus
}
#endif
