/* SPDX-License-Identifier: GPL-2.0-only */
/* Lünette <-> Werk: fills the UI state (ui/ow_ui.h's ow_state) from the
 * Werk services once a second, and adds the KaliberOS-only pages: my
 * apps (installed Complications), notifications as an app, the ringing
 * alarm. */
#include <stdio.h>
#include <string.h>
#include "luenette.h"
#include "../ui/ow_ui.h"
#include "../ui/ow_widgets.h"
#include "../apps/ow_app.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"

static ow_state S;
static char note_app[3][WERK_NOTIFY_APP_MAX];
static char note_text[3][WERK_NOTIFY_TITLE_MAX + WERK_NOTIFY_BODY_MAX + 2];
static uint32_t s_notes_seen;   /* newest id shown, to rebuild the list only on change */

/* WMO code (werk/weather) -> the UI's six weather pictures. */
static uint8_t wmo_to_ow(int code) {
    if (code == 0) return 0;
    if (code == 1 || code == 2) return 1;
    if (code == 3 || code == 45 || code == 48) return 2;
    if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) return 3;
    if ((code >= 71 && code <= 77) || code == 85 || code == 86) return 4;
    if (code >= 95) return 5;
    return 2;
}

static int16_t c10(int16_t v) { return (int16_t)(v >= 0 ? (v + 5) / 10 : (v - 5) / 10); }

static void fill_state(void) {
    owf_values *v = &S.v;
    uint32_t steps = werk_health_today();
    v->steps = steps;
    v->step_goal = (uint32_t)werk_settings()->step_goal;
    v->kcal = werk_health_kcal(steps);
    v->kcal_goal = 500;
    v->distance_m = werk_health_distance_m(steps);
    v->heart = werk_health_last_hr();
    v->unread = (uint8_t)werk_notify_unread();
    v->lang = strcmp(werk_settings()->language, "de") != 0;
    S.bluetooth_on = lu_platform_link() == LU_LINK_SECURE;

    const werk_weather_t *w = werk_weather();
    ow_weather *ow = &S.weather;
    ow->valid = w->updated != 0;
    if (ow->valid) {
        ow->temp = c10(w->temp_c10); ow->low = c10(w->lo_c10); ow->high = c10(w->hi_c10);
        ow->code = wmo_to_ow(w->code);
        snprintf(ow->city, sizeof ow->city, "%.23s", w->city);
        for (int i = 0; i < 3; i++) {
            int k = i + 1 < w->ndays ? i + 1 : (w->ndays ? w->ndays - 1 : 0);
            ow->days[i].low = c10(w->days[k].lo_c10);
            ow->days[i].high = c10(w->days[k].hi_c10);
            ow->days[i].code = wmo_to_ow(w->days[k].code);
        }
        v->temperature = ow->temp;
        v->weather = ow->code;
    }

    int n = werk_notify_count();
    S.notes = (uint8_t)(n > 3 ? 3 : n);
    for (int i = 0; i < S.notes; i++) {
        const werk_notification_t *e = werk_notify_at(i);
        snprintf(note_app[i], sizeof note_app[i], "%s", e->app);
        if (e->title[0] && e->body[0]) snprintf(note_text[i], sizeof note_text[i], "%s: %s", e->title, e->body);
        else snprintf(note_text[i], sizeof note_text[i], "%s", e->title[0] ? e->title : e->body);
        S.note_app[i] = note_app[i];
        S.note_text[i] = note_text[i];
    }
}

void lu_start(void) {
    memset(&S, 0, sizeof S);
    fill_state();
    ow_ui_create(&S);
}

void lu_refresh(void) {
    ow_settings_load();   /* a JS app may have changed settings through jw.settings */
    fill_state();
    const werk_notification_t *top = werk_notify_at(0);
    uint32_t newest = top ? top->id : 0;
    if (newest != s_notes_seen) { s_notes_seen = newest; ow_ui_apps_changed(); }
    ow_ui_update();
}

void lu_tick(void) { ow_app_tick(); }

void lu_home(void) {
    while (ow_app_depth()) ow_app_back();
    ow_ui_show(OW_TILE_FACE);
}

void lu_back(void) {
    if (ow_app_depth()) ow_app_back();
    else ow_ui_show(OW_TILE_FACE);
}

/* ---------------------------------------------------- ringing alarm */

static int s_ring = -1;

static void on_dismiss(lv_event_t *e) { LV_UNUSED(e); werk_alarm_dismiss(s_ring); ow_app_back(); }
static void on_snooze(lv_event_t *e) { LV_UNUSED(e); werk_alarm_snooze(s_ring, werk_port_now(), 0); ow_app_back(); }

static void ring_open(lv_obj_t *scr, const char *arg) {
    LV_UNUSED(arg);
    const werk_alarm_t *a = werk_alarm_get(s_ring);
    lv_obj_t *ic = ow_label(scr, &ow_icon_56, OW_YELLOW, OW_ICON_ALARM);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *t = ow_label(scr, &ow_font_64, 0xFFFFFF, "");
    if (a) lv_label_set_text_fmt(t, "%02u:%02u", a->hour, a->minute);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 120);
    lv_obj_t *l = ow_label(scr, &ow_font_28, OW_YELLOW, a && a->label[0] ? a->label : "Wecker");
    lv_obj_align(l, LV_ALIGN_TOP_MID, 0, 210);
    lv_obj_t *s = ow_button(scr, 104, 0x3A3A3C, OW_ICON_SLEEP, on_snooze, 0);
    lv_obj_align(s, LV_ALIGN_BOTTOM_LEFT, (OW_W - 368) / 2 + 54, -36);
    lv_obj_t *d = ow_button(scr, 104, OW_YELLOW, LV_SYMBOL_CLOSE, on_dismiss, 0);
    lv_obj_set_style_text_color(lv_obj_get_child(d, 0), lv_color_black(), 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_RIGHT, -(OW_W - 368) / 2 - 54, -36);
}
static const ow_app ring_app = { "alarm.ring", "Wecker", OW_ICON_ALARM, OW_YELLOW, ring_open, 0, 0 };

void lu_werk_event(const werk_event_t *ev) {
    if (ev->type == WERK_EV_ALARM) {
        if (ow_app_top() == &ring_app) ow_app_back();
        s_ring = ev->id;
        ow_app_open(&ring_app, 0);
    } else if (ev->type == WERK_EV_TIMER_DONE) {
        const ow_app *t = ow_app_find("timer");
        if (ow_app_top() != t) ow_app_open(t, 0);   /* its tick switches to "done" */
    } else if (ev->type == WERK_EV_GOAL_REACHED || ev->type == WERK_EV_DAY_ROLLOVER) {
        lu_refresh();
    }
}

/* ------------------------------------------------ notifications app */

static lv_obj_t *notes_box;

static void on_clear(lv_event_t *e) { LV_UNUSED(e); werk_notify_clear(); ow_app_back(); }

static void notes_open(lv_obj_t *scr, const char *arg) {
    LV_UNUSED(arg);
    notes_box = ow_page(scr, "Mitteilungen", 0xFFFFFF);
    int n = werk_notify_count();
    if (!n) {
        lv_obj_t *l = ow_label(notes_box, &ow_font_20, OW_GREY, "Keine Mitteilungen");
        lv_obj_set_style_pad_top(l, 140, 0);
        return;
    }
    for (int i = 0; i < n; i++) {
        const werk_notification_t *e = werk_notify_at(i);
        lv_obj_t *card = lv_obj_create(notes_box);
        lv_obj_remove_style_all(card);
        lv_obj_set_size(card, OW_W - 32, LV_SIZE_CONTENT);
        lv_obj_set_style_radius(card, 28, 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(OW_CARD), 0);
        lv_obj_set_style_pad_all(card, 16, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        ow_label(card, &ow_font_20, e->read ? OW_GREY : OW_BLUE, e->app);
        lv_obj_t *t = ow_label(card, &ow_font_20, 0xFFFFFF, e->title);
        lv_obj_set_width(t, OW_W - 64);
        lv_label_set_long_mode(t, LV_LABEL_LONG_MODE_WRAP);
        if (e->body[0]) {
            lv_obj_t *b = ow_label(card, &ow_font_20, 0xC7C7CC, e->body);
            lv_obj_set_width(b, OW_W - 64);
            lv_label_set_long_mode(b, LV_LABEL_LONG_MODE_WRAP);
        }
    }
    lv_obj_t *c = ow_row(notes_box, LV_SYMBOL_TRASH, OW_RED, "Alle löschen", 0);
    lv_obj_add_event_cb(c, on_clear, LV_EVENT_SHORT_CLICKED, 0);
    werk_notify_mark_all_read();
}
const ow_app ow_app_notes = { "notes", "Mitteilungen", LV_SYMBOL_BELL, OW_RED, notes_open, 0, 0 };

/* ---------------------------------------------------------- my apps */

static lu_js_app_t s_apps[LU_JS_APPS_MAX];

static void on_open_js(lv_event_t *e) { lu_open_js(s_apps[(intptr_t)lv_event_get_user_data(e)].id); }

static void on_pin(lv_event_t *e) {
    intptr_t i = (intptr_t)lv_event_get_user_data(e);
    if (lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED)) {
        if (werk_settings_pin(s_apps[i].id) < 0) {   /* three slots taken */
            lv_obj_remove_state(lv_event_get_target(e), LV_STATE_CHECKED);
            lu_platform_vibrate(60);
        }
    } else {
        werk_settings_unpin(s_apps[i].id);
    }
    ow_ui_apps_changed();
}

static void jsapps_open(lv_obj_t *scr, const char *arg) {
    LV_UNUSED(arg);
    lv_obj_t *box = ow_page(scr, "Meine Apps", OW_BLUE);
    int n = lu_js_apps(s_apps, LU_JS_APPS_MAX);
    if (!n) {
        lv_obj_t *l = ow_label(box, &ow_font_20, OW_GREY, "Noch keine Apps installiert");
        lv_obj_set_style_pad_top(l, 120, 0);
        return;
    }
    for (int i = 0; i < n; i++) {
        lv_obj_t *row = ow_row(box, OW_ICON_CODE, s_apps[i].colour, s_apps[i].name, 0);
        lv_obj_set_width(lv_obj_get_child(row, 1), 170);
        lv_obj_add_event_cb(row, on_open_js, LV_EVENT_SHORT_CLICKED, (void *)(intptr_t)i);
        lv_obj_t *sw = ow_switch(row, s_apps[i].pinned, on_pin, (void *)(intptr_t)i);
        lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -6, 0);
    }
    lv_obj_t *hint = ow_label(box, &ow_font_20, OW_GREY, "Schalter = im Hauptmenü");
    LV_UNUSED(hint);
}
const ow_app ow_app_jsapps = { "jsapps", "Meine Apps", OW_ICON_CODE, OW_BLUE, jsapps_open, 0, 0 };

/* ------------------------------------------------------ phone link */

static const char *link_text(int st) {
    switch (st) {
    case LU_LINK_ADV:     return "Wartet auf KaliberLink";
    case LU_LINK_UP:      return "Verbindet …";
    case LU_LINK_SECURE:  return "Verbunden";
    case LU_LINK_PASSKEY: return "Kopplung läuft";
    default:              return "Aus";
    }
}

static lv_obj_t *phone_state;
static int s_link_shown = -1;

static void on_forget(lv_event_t *e) {
    LV_UNUSED(e);
    lu_platform_forget();
    lv_label_set_text(phone_state, link_text(lu_platform_link()));
}

static void phone_open(lv_obj_t *scr, const char *arg) {
    LV_UNUSED(arg);
    lv_obj_t *box = ow_page(scr, "Telefon", OW_BLUE);
    lv_obj_t *ic = ow_round_icon(box, 96, OW_BLUE, LV_SYMBOL_BLUETOOTH);
    LV_UNUSED(ic);
    phone_state = ow_label(box, &ow_font_28, 0xFFFFFF, link_text(lu_platform_link()));
    lv_obj_t *h = ow_label(box, &ow_font_20, OW_GREY,
                           "KaliberLink auf dem Handy öffnen und \"KaliberOS\" wählen. "
                           "Die Uhr zeigt dann einen Code zum Eintippen.");
    lv_obj_set_width(h, OW_W - 64);
    lv_label_set_long_mode(h, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_style_text_align(h, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_t *f = ow_row(box, LV_SYMBOL_TRASH, OW_RED, "Kopplung löschen", 0);
    lv_obj_add_event_cb(f, on_forget, LV_EVENT_SHORT_CLICKED, 0);
}

static void phone_tick(void) {
    static int last = -1;
    int st = lu_platform_link();
    if (phone_state && ow_app_top() == ow_app_find("phone") && st != last)
        lv_label_set_text(phone_state, link_text(st));
    last = st;
}

const ow_app ow_app_phone = { "phone", "Telefon", OW_ICON_PHONE, OW_BLUE, phone_open, phone_tick, 0 };

/* Passkey: on lv_layer_top, above whatever page is open - pairing comes
 * from the phone, the user can be anywhere on the watch. */
static lv_obj_t *s_pk;

void lu_link_changed(void) {
    int st = lu_platform_link();
    if (st == s_link_shown) return;
    s_link_shown = st;
    if (s_pk) { lv_obj_delete(s_pk); s_pk = NULL; }
    if (st == LU_LINK_PASSKEY) {
        s_pk = lv_obj_create(lv_layer_top());
        lv_obj_remove_style_all(s_pk);
        lv_obj_set_size(s_pk, LV_PCT(100), LV_PCT(100));
        lv_obj_set_style_bg_opa(s_pk, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(s_pk, lv_color_black(), 0);
        lv_obj_t *i = ow_round_icon(s_pk, 96, OW_BLUE, LV_SYMBOL_BLUETOOTH);
        lv_obj_align(i, LV_ALIGN_TOP_MID, 0, 40);
        lv_obj_t *t = ow_label(s_pk, &ow_font_28, 0xFFFFFF, "Mit Handy koppeln");
        lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 160);
        lv_obj_t *k = ow_label(s_pk, &ow_font_64, OW_BLUE, "");
        lv_label_set_text_fmt(k, "%06lu", (unsigned long)lu_platform_passkey());
        lv_obj_align(k, LV_ALIGN_TOP_MID, 0, 220);
        lv_obj_t *h = ow_label(s_pk, &ow_font_20, OW_GREY, "Diesen Code in KaliberLink eingeben");
        lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 320);
    }
    S.bluetooth_on = st == LU_LINK_SECURE;
    phone_tick();
    ow_ui_update();
}

void lu_set_music(const char *title, const char *artist, int playing, int volume) {
    ow_music *m = &S.music;
    snprintf(m->title, sizeof m->title, "%s", title ? title : "");
    snprintf(m->artist, sizeof m->artist, "%s", artist ? artist : "");
    m->playing = playing != 0;
    m->volume = (uint8_t)(volume < 0 ? 0 : volume > 100 ? 100 : volume);
    const ow_app *mu = ow_app_find("music");
    if (ow_app_top() == mu) { ow_app_back(); ow_app_open(mu, 0); }   /* redraw with the new track */
}

/* "Find my watch": a full page with a stop button; the launcher buzzes. */
static void on_found(lv_event_t *e) {
    LV_UNUSED(e);
    lu_platform_send("find", "stop", 4);
    ow_app_back();
}

static void find_open(lv_obj_t *scr, const char *arg) {
    LV_UNUSED(arg);
    lv_obj_t *ic = ow_round_icon(scr, 120, OW_GREEN, OW_ICON_PHONE);
    lv_obj_align(ic, LV_ALIGN_TOP_MID, 0, 60);
    lv_obj_t *t = ow_label(scr, &ow_font_28, 0xFFFFFF, "Uhr wird gesucht");
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 210);
    lv_obj_t *b = ow_button(scr, 120, OW_GREEN, LV_SYMBOL_OK, on_found, 0);
    lv_obj_align(b, LV_ALIGN_BOTTOM_MID, 0, -50);
}
static const ow_app find_app = { "find", "Suchen", OW_ICON_PHONE, OW_GREEN, find_open, 0, 0 };

void lu_find(int on) {
    if (on && ow_app_top() != &find_app) ow_app_open(&find_app, 0);
    if (!on && ow_app_top() == &find_app) ow_app_back();
}

void lu_show_menu(void) {
    while (ow_app_depth()) ow_app_back();
    ow_ui_show(OW_TILE_APPS);
}
