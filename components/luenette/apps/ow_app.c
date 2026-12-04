/* SPDX-License-Identifier: GPL-2.0-only */
#include "ow_app.h"
#include "../kaliber/luenette.h"
#include "../sys/ow_sys.h"
#include "werk/settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEPTH 4
static struct { const ow_app *app; lv_obj_t *scr; } stack[DEPTH];
static int depth;

static void gesture(lv_event_t *e) {
    LV_UNUSED(e);
    if (lv_indev_get_gesture_dir(lv_indev_active()) == LV_DIR_RIGHT) ow_app_back();
}

void ow_app_open(const ow_app *a, const char *arg) {
    if (!a || depth == DEPTH) return;
    lv_obj_t *scr = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(scr);
    lv_obj_set_size(scr, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(scr, lv_color_black(), 0);
    lv_obj_set_style_text_color(scr, lv_color_white(), 0);
    lv_obj_set_clickable(scr, true);
    lv_obj_set_scrollable(scr, false);
    lv_obj_add_event_cb(scr, gesture, LV_EVENT_GESTURE, 0);
    stack[depth].app = a; stack[depth].scr = scr; depth++;
    a->open(scr, arg);
}

void ow_app_back(void) {
    if (!depth) return;
    depth--;
    if (stack[depth].app->close) stack[depth].app->close();
    lv_obj_delete(stack[depth].scr);
}

int ow_app_depth(void) { return depth; }
const ow_app *ow_app_top(void) { return depth ? stack[depth - 1].app : 0; }
void ow_app_tick(void) { if (depth && stack[depth - 1].app->tick) stack[depth - 1].app->tick(); }

/* KaliberOS: no app store yet (needs the phone bridge, unification.md §6);
 * "Meine Apps" lists installed Complications (kaliber/lu_jsapps.c). */
extern const ow_app ow_app_stopwatch, ow_app_timer, ow_app_alarm, ow_app_lamp, ow_app_settings, ow_app_faces,
    ow_app_weather, ow_app_music, ow_app_heart, ow_app_jsapps, ow_app_notes, ow_app_phone;
static const ow_app *const BUILTIN[] = { &ow_app_heart, &ow_app_weather, &ow_app_music, &ow_app_stopwatch, &ow_app_timer,
                                         &ow_app_alarm, &ow_app_notes, &ow_app_phone, &ow_app_lamp, &ow_app_faces, &ow_app_jsapps,
                                         &ow_app_settings };

/* KaliberOS: apps that need hardware the board lacks are left out. */
static const ow_app *avail[sizeof BUILTIN / sizeof BUILTIN[0]];
static unsigned navail;

static void build_avail(void) {
    if (navail) return;
    int heart = lu_platform_has_heart();
    for (unsigned i = 0; i < sizeof BUILTIN / sizeof BUILTIN[0]; i++)
        if (BUILTIN[i] != &ow_app_heart || heart) avail[navail++] = BUILTIN[i];
}

const ow_app *const *ow_app_builtin(unsigned *count) { build_avail(); *count = navail; return avail; }

const ow_app *ow_app_find(const char *id) {
    build_avail();
    for (unsigned i = 0; i < navail; i++) if (!strcmp(avail[i]->id, id)) return avail[i];
    return 0;
}

/* ---- settings ----
 * KaliberOS: werk/settings is the one store (NVS, shared with jw.settings);
 * this struct is the UI's view of it, read on load and written back on save. */

static ow_settings settings = { .brightness = 60, .aod = 1, .face = "kaliber" };

ow_settings *ow_settings_get(void) { return &settings; }

void ow_settings_load(void) {
    const werk_settings_t *w = werk_settings();
    settings.brightness = (uint8_t)w->brightness;
    settings.aod = w->aod_mode != WERK_AOD_OFF;
    settings.dnd = w->dnd != 0;
    settings.vibration = w->vibration != 0;
    settings.lang = strcmp(w->language, "de") != 0;     /* 0 Deutsch, 1 English */
    settings.h12 = w->hour24 == 0;
    settings.raise_to_wake = w->wake_on_raise != 0;
    snprintf(settings.face, sizeof settings.face, "%.31s", w->watchface[0] ? w->watchface : "kaliber");
}

void ow_settings_save(void) {
    werk_settings_set_int("brightness", settings.brightness < 5 ? 5 : settings.brightness);
    werk_settings_set_int("aod", settings.aod ? WERK_AOD_FACE : WERK_AOD_OFF);
    werk_settings_set_int("dnd", settings.dnd);
    /* vibration is a 0..3 strength in Werk; the switch keeps a set strength */
    int32_t vib = werk_settings()->vibration;
    werk_settings_set_int("vibration", settings.vibration ? (vib ? vib : 2) : 0);
    werk_settings_set_str("language", settings.lang ? "en" : "de");
    werk_settings_set_int("hour24", !settings.h12);
    werk_settings_set_int("wake_on_raise", settings.raise_to_wake);
    werk_settings_set_str("watchface", strcmp(settings.face, "kaliber") ? settings.face : "");
}
