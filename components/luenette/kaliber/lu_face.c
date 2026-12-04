/* SPDX-License-Identifier: GPL-2.0-only */
/* The built-in KaliberOS watch face, drawn with LVGL widgets in the
 * openWatchOS look (dark, terminal-style brand line, big blue digits,
 * four value tiles). Shown whenever no stock face file fits the panel.
 * Tiles open what they show: steps -> activity, pulse -> heart rate. */
#include <stdio.h>
#include "luenette.h"
#include "../ui/ow_ui.h"
#include "../ui/ow_widgets.h"
#include "../apps/ow_app.h"

LV_FONT_DECLARE(lu_font_time)   /* kaliber/fonts: Inter Display 120 px, digits and ':' */

#define ACCENT 0x2E9BFF
#define DIM    0x6E6E73
#define LINE   0x3A3A3C

static const char *const WD[2][7] = { { "MO", "DI", "MI", "DO", "FR", "SA", "SO" },
                                      { "MO", "TU", "WE", "TH", "FR", "SA", "SU" } };

static lv_obj_t *date_l, *pwr_l, *time_l, *sec_l, *bar, *val[4];

static void open_activity(lv_event_t *e) { LV_UNUSED(e); ow_ui_show(OW_TILE_ACTIVITY); }
static void open_heart(lv_event_t *e) { LV_UNUSED(e); ow_app_open(ow_app_find("heart"), 0); }
static void open_weather(lv_event_t *e) { LV_UNUSED(e); ow_app_open(ow_app_find("weather"), 0); }
static int has_hr;   /* no sensor: the second tile is the weather instead of "--" */
static void open_settings(lv_event_t *e) { LV_UNUSED(e); ow_app_open(ow_app_find("settings"), 0); }

static lv_obj_t *mono(lv_obj_t *p, const lv_font_t *f, uint32_t c, const char *t) {
    lv_obj_t *l = ow_label(p, f, c, t);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    return l;
}

void lu_face_create(lv_obj_t *parent) {
    const int M = 24, W = OW_W;
    lv_obj_t *brand = mono(parent, &ow_font_28, ACCENT, "KALIBER");
    lv_obj_set_pos(brand, M, 20);

    lv_obj_t *pill = lv_obj_create(parent);
    lv_obj_remove_style_all(pill);
    lv_obj_set_size(pill, 92, 34);
    lv_obj_set_style_radius(pill, 17, 0);
    lv_obj_set_style_border_width(pill, 2, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(LINE), 0);
    lv_obj_set_pos(pill, W - M - 92, 20);
    lv_obj_t *link = ow_label(pill, &ow_font_20, 0xFFFFFF, LV_SYMBOL_SETTINGS " SET");
    lv_obj_center(link);
    lv_obj_set_clickable(pill, true);
    lv_obj_add_event_cb(pill, open_settings, LV_EVENT_SHORT_CLICKED, 0);

    date_l = mono(parent, &ow_font_20, 0xFFFFFF, "");
    lv_obj_set_pos(date_l, M, 70);
    pwr_l = mono(parent, &ow_font_20, 0xFFFFFF, "");
    lv_obj_align(pwr_l, LV_ALIGN_TOP_RIGHT, -M, 70);

    time_l = ow_label(parent, &lu_font_time, ACCENT, "");
    lv_obj_set_pos(time_l, M - 6, 104);
    sec_l = ow_label(parent, &ow_font_28, ACCENT, "");
    lv_obj_align(sec_l, LV_ALIGN_TOP_RIGHT, -M, 186);

    bar = lv_bar_create(parent);
    lv_obj_set_size(bar, W - 2 * M, 6);
    lv_obj_set_pos(bar, M, 238);
    lv_bar_set_range(bar, 0, 59);
    lv_obj_set_style_bg_color(bar, lv_color_hex(LINE), LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_white(), LV_PART_INDICATOR);
    lv_obj_set_style_radius(bar, 3, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 3, LV_PART_INDICATOR);

    has_hr = lu_platform_has_heart();
    const char *const CAP[4] = { "STEPS", has_hr ? "PULSE" : "TEMP", "KCAL", "KM" };
    const int tw = (W - 2 * M - 14) / 2, th = 84;
    for (int i = 0; i < 4; i++) {
        lv_obj_t *t = lv_obj_create(parent);
        lv_obj_remove_style_all(t);
        lv_obj_set_size(t, tw, th);
        lv_obj_set_pos(t, M + (i % 2) * (tw + 14), 260 + (i / 2) * (th + 12));
        lv_obj_set_style_border_width(t, 2, 0);
        lv_obj_set_style_border_color(t, lv_color_hex(LINE), 0);
        lv_obj_set_style_radius(t, 8, 0);
        lv_obj_set_style_bg_color(t, lv_color_hex(0x1C1C1E), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(t, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_clickable(t, true);
        lv_obj_set_scrollable(t, false);
        if (i == 0 || i == 2) lv_obj_add_event_cb(t, open_activity, LV_EVENT_SHORT_CLICKED, 0);
        if (i == 1) lv_obj_add_event_cb(t, has_hr ? open_heart : open_weather, LV_EVENT_SHORT_CLICKED, 0);
        lv_obj_t *c = mono(t, &ow_font_20, DIM, CAP[i]);
        lv_obj_set_pos(c, 14, 8);
        val[i] = ow_label(t, &ow_font_40, 0xFFFFFF, "");
        lv_obj_set_pos(val[i], 14, 32);
    }

    lv_obj_t *prompt = mono(parent, &ow_font_20, DIM, "kaliber@c6:~$ _");
    lv_obj_align(prompt, LV_ALIGN_BOTTOM_MID, 0, -10);
}

void lu_face_update(const owf_values *v) {
    if (!time_l) return;
    char t[40];
    int h = v->hour;
    if (v->h12) { h %= 12; if (!h) h = 12; }
    lv_label_set_text_fmt(time_l, "%02d:%02u", h, v->minute);
    lv_label_set_text_fmt(sec_l, "%02u", v->second);
    lv_bar_set_value(bar, v->second, LV_ANIM_OFF);
    snprintf(t, sizeof t, "%s %02u.%02u.%04u", WD[v->lang ? 1 : 0][v->weekday % 7], v->day, v->month, v->year);
    lv_label_set_text(date_l, t);
    if (v->battery) lv_label_set_text_fmt(pwr_l, "PWR %u%%", v->battery);
    else lv_label_set_text(pwr_l, "PWR --");
    lv_label_set_text_fmt(val[0], "%lu", (unsigned long)v->steps);
    if (has_hr && v->heart) lv_label_set_text_fmt(val[1], "%lu", (unsigned long)v->heart);
    else if (!has_hr && ow_ui_state()->weather.valid) lv_label_set_text_fmt(val[1], "%d°", v->temperature);
    else lv_label_set_text(val[1], "--");
    lv_label_set_text_fmt(val[2], "%lu", (unsigned long)v->kcal);
    lv_label_set_text_fmt(val[3], "%lu.%02lu", (unsigned long)(v->distance_m / 1000),
                          (unsigned long)(v->distance_m % 1000 / 10));
}
