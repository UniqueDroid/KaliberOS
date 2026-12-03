/**
 * Kaliber core — central event bus.
 *
 * Single-consumer model: the js_task is the only consumer. Everything else
 * (ISRs, net_task, power manager) is a producer. This keeps the threading
 * model trivial and QuickJS-safe (the engine is not thread-safe).
 */
#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "esp_err.h"
#include "board_hal/board.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    EV_NONE = 0,
    EV_BUTTON,          /* arg = kb_button_t                                 */
    /* arg = (x << 16) | y, both normalized 0..1000 (permille of panel
     * w/h) - a board's raw pixel resolution never crosses this
     * boundary, same reasoning display_ops_t already applies to blit
     * coordinates. First consumer (launcher.c dispatch(), 2026-09-07's
     * touch bring-up) only asks "was there a tap", not "where" - the
     * position is carried now anyway, not added later, because wave 2's
     * real touch UI (js-api.md §6) will need it and re-deriving it from
     * a bare "something happened" signal isn't possible after the fact. */
    EV_TOUCH_TAP,
    /* arg = kb_swipe_dir_t. A board's touch driver classifies its own
     * raw sample path (position over time) into this before posting -
     * see board_hal/board.h's kb_swipe_dir_t comment for why nothing
     * finer-grained (velocity, path curvature) crosses this boundary:
     * Phase 1.1's scope is direction only. */
    EV_TOUCH_SWIPE,
    EV_TICK_MINUTE,
    EV_TIMER,           /* arg = js timer id                                 */
    EV_NET_RESULT,      /* payload = net_result_t*, ownership -> consumer    */
    EV_APP_INSTALLED,   /* payload = char* app id, ownership -> consumer     */
    EV_LOW_BATTERY,
    EV_IDLE_TIMEOUT,    /* power manager requests suspend                    */
    EV_SHUTDOWN,
    /* Brücke (components/bruecke, docs/concept/bruecke-protocol.md): the
     * BLE task only posts, js_task applies - Werk stays single-threaded. */
    EV_BRIDGE,          /* payload = char* message "<channel> <payload>", NUL-terminated */
    EV_BRIDGE_STATE,    /* arg = bruecke_state_t                             */
    EV_BRIDGE_BULK,     /* arg = (kind << 1) | ok, kind: 1 install, 2 ota     */
} event_type_t;

typedef struct {
    event_type_t type;
    uint32_t     arg;
    void        *payload;   /* heap-allocated; consumer frees                */
} event_t;

esp_err_t kb_bus_init(size_t queue_len);

/* Post from task context. Copies the event struct. */
esp_err_t kb_bus_post(const event_t *ev);

/* Post from ISR context. */
esp_err_t kb_bus_post_from_isr(const event_t *ev, bool *hp_task_woken);

/* Blocking receive with timeout; returns false on timeout.
 * Only ever called from js_task. */
bool kb_bus_receive(event_t *out, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
