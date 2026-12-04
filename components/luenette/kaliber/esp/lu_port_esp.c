/* SPDX-License-Identifier: GPL-2.0-only */
/* Lünette on the device: LVGL display + touch on the board HAL, the
 * platform hooks, and the loop step the launcher runs while the UI is
 * showing. Display: partial rendering into a 40-row buffer, flushed
 * through display_ops_t.blit_region as big-endian RGB565 - the same path
 * the JS stripe renderer uses, so both can own the panel in turn. */
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_rom_sys.h"
#include "esp_system.h"
#include "board_hal/board.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "luenette.h"
#include "lu_port.h"

static const char *TAG = "luenette";

#define BUF_ROWS 32   /* = the QSPI bus's max transfer (board.c), one DMA per flush */

static lv_display_t *s_disp;
static uint8_t *s_buf;
static int64_t s_last_tick_ms, s_last_refresh_ms;

static uint32_t tick_cb(void) { return (uint32_t)(esp_timer_get_time() / 1000); }

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    const board_desc_t *b = board_get();
    int w = lv_area_get_width(a), h = lv_area_get_height(a);
    lv_draw_sw_rgb565_swap(px, (uint32_t)(w * h));   /* LVGL little-endian -> panel big-endian */
    b->display->blit_region(a->x1, a->y1, w, h, px);
    if (lv_display_flush_is_last(d)) b->display->end_frame(false);
    lv_display_flush_ready(d);
}

/* The CO5300/SH8601 only takes windows that start on an even column/row
 * and span an even number of them; an odd area lands shifted by a pixel
 * - the torn row edges, sheared digits and half-drawn icons on the first
 * device photos (2026-12-04). The JS stripe path never hit this, it always
 * sent whole 410-px rows from row 0 in steps of 32. */
static void rounder_cb(lv_event_t *e) {
    lv_area_t *a = lv_event_get_param(e);
    a->x1 &= ~1;
    a->y1 &= ~1;
    a->x2 |= 1;
    a->y2 |= 1;
}

static void touch_cb(lv_indev_t *in, lv_indev_data_t *data) {
    (void)in;
    int16_t x = 0, y = 0;
    const board_desc_t *b = board_get();
    bool down = b->input->touch_read && b->input->touch_read(&x, &y);
    data->point.x = x;
    data->point.y = y;
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

esp_err_t lu_port_start(void) {
    const board_desc_t *b = board_get();
    lv_init();
    lv_tick_set_cb(tick_cb);
    s_disp = lv_display_create(b->caps.disp_w, b->caps.disp_h);
    size_t sz = (size_t)b->caps.disp_w * BUF_ROWS * 2;
    s_buf = heap_caps_malloc(sz, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!s_buf) { ESP_LOGE(TAG, "no RAM for the %u B draw buffer", (unsigned)sz); return ESP_ERR_NO_MEM; }
    lv_display_set_buffers(s_disp, s_buf, NULL, sz, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_disp, flush_cb);
    lv_display_add_event_cb(s_disp, rounder_cb, LV_EVENT_INVALIDATE_AREA, NULL);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, touch_cb);
    lu_gfx_text_install();
    lu_start();
    lu_platform_brightness((unsigned)werk_settings()->brightness);
    ESP_LOGI(TAG, "up: %dx%d, draw buffer %u B, free heap %u B", b->caps.disp_w, b->caps.disp_h,
             (unsigned)sz, (unsigned)esp_get_free_heap_size());
    return ESP_OK;
}

uint32_t lu_port_step(void) {
    int64_t now = esp_timer_get_time() / 1000;
    if (now - s_last_tick_ms >= 100) { s_last_tick_ms = now; lu_tick(); }
    if (now - s_last_refresh_ms >= 1000) { s_last_refresh_ms = now; lu_refresh(); }
    uint32_t next = lv_timer_handler();
    return next > 30 ? 30 : next;   /* touch needs ~30 Hz polling */
}

void lu_port_resume(void) {
    /* The JS stripe renderer had the panel: everything must be redrawn. */
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lu_refresh();
}

/* ------------------------------------------------------------ hooks */

void lu_platform_vibrate(unsigned ms) {
    const board_desc_t *b = board_get();
    if (!b->vibrator->start) return;   /* the C6 has no motor */
    b->vibrator->start();
    esp_rom_delay_us(ms > 300 ? 300000 : ms * 1000);
    b->vibrator->stop();
}

void lu_platform_brightness(unsigned percent) {
    const board_desc_t *b = board_get();
    if (b->display->set_brightness) b->display->set_brightness((uint8_t)percent);
}

unsigned lu_platform_battery(void) {
    const board_desc_t *b = board_get();
    uint32_t mv = b->power->battery_mv ? b->power->battery_mv() : 0;
    if (!mv) return 0;
    int p = ((int)mv - 3300) * 100 / 900;
    return (unsigned)(p < 1 ? 1 : p > 100 ? 100 : p);
}

const char *lu_platform_root(void) { return "/apps/.luenette"; }
