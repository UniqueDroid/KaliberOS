/* SPDX-License-Identifier: GPL-2.0-only */
/**
 * Lünette simulator - the LVGL watch UI (components/luenette) with the
 * real Werk services, on the PC, no window: a scripted finger, PNGs out.
 * Display like on the C6: 410 x 502, partial draw buffer of 40 rows,
 * flushed as big-endian RGB565 (what the panel takes).
 *
 *   tools/sim/build_lu.sh
 *   tools/sim/out/lu_sim <script> <out-dir>
 *
 * Script, one command per line (# comments):
 *   time 2026-12-03 10:08:34   wait <ms>        render <name>
 *   tap <x> <y>                tap_text <text>  swipe left|right|up|down
 *   open <app-id>              home             show face|apps|control|activity|notes
 *   notify <app>|<title>|<body>                 weather <temp> <wmo> <city>
 *   steps <raw>                hr <bpm>         set <key> <value>
 *   alarm <h> <m> <days> <label>                timer <seconds>
 *   expect_text <text>         a visible label contains it, else the run fails
 *   expect_app <id>            the app on top is <id> ("-" = none)
 */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "lvgl.h"
#include "luenette.h"
#include "../ui/ow_ui.h"
#include "../apps/ow_app.h"
#include "werk/werk.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/chrono.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "png_write.h"

#define W 410
#define H 502

static uint16_t screen[W * H];   /* big-endian RGB565, as the panel gets it */
static const char *outdir;
static int fails;
static char root[512];

/* ------------------------------------------------------------- clock */

static uint64_t s_ms;
static int64_t  s_wall_base;
int64_t  werk_port_now(void) { return s_wall_base + (int64_t)(s_ms / 1000); }
uint64_t werk_port_now_ms(void) { return s_ms; }

/* ------------------------------------------------------------- hooks */

static const lu_js_app_t JS[] = {
    { "de.jan.hallo", "Hallo", 0xFF375F, false },
    { "de.jan.uhr", "Uhr", 0xFF9F0A, false },
    { "de.jan.sokoban", "Sokoban", 0x30D158, false },
};

int lu_js_apps(lu_js_app_t *out, int max) {
    int n = 0;
    for (size_t i = 0; i < sizeof JS / sizeof JS[0] && n < max; i++, n++) {
        out[n] = JS[i];
        out[n].pinned = werk_settings_pin_slot(JS[i].id) >= 0;
    }
    return n;
}
void lu_open_js(const char *id) { printf("  [launcher: start Complication %s]\n", id); }
/* Brücke stand-in: "link <state> [passkey]" in a .lu script sets it. */
int sim_link = 0;
uint32_t sim_passkey = 0;
int lu_platform_send(const char *ch, const char *t, unsigned n) {
    if (sim_link != LU_LINK_SECURE) return 0;
    printf("  [phone <- %s %.*s]\n", ch, (int)n, t);
    return 1;
}
int lu_platform_link(void) { return sim_link; }
int lu_platform_has_heart(void) { return 0; }   /* like the C6 reference */
uint32_t lu_platform_passkey(void) { return sim_passkey; }
void lu_platform_forget(void) { printf("  [bruecke: bonds cleared]\n"); sim_link = LU_LINK_ADV; }
void lu_platform_vibrate(unsigned ms) { printf("  [vibrate %u ms]\n", ms); }
void lu_platform_brightness(unsigned p) { printf("  [brightness %u%%]\n", p); }
unsigned lu_platform_battery(void) { return 80; }
const char *lu_platform_root(void) { return root; }

/* ---------------------------------------------------------- display */

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    uint32_t w = (uint32_t)lv_area_get_width(a);
    lv_draw_sw_rgb565_swap(px, w * (uint32_t)lv_area_get_height(a));   /* like the C6 port */
    for (int y = a->y1; y <= a->y2; y++)
        memcpy(&screen[y * W + a->x1], px + (size_t)(y - a->y1) * w * 2, w * 2);
    lv_display_flush_ready(d);
}

static struct { int x, y, pressed; } finger;
static void read_finger(lv_indev_t *in, lv_indev_data_t *d) {
    LV_UNUSED(in);
    d->point.x = finger.x; d->point.y = finger.y;
    d->state = finger.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static uint32_t tick_cb(void) { return (uint32_t)s_ms; }

/* Like the launcher's loop: LVGL every 10 ms, app tick every 100 ms,
 * Werk + UI refresh every second, Werk events into the UI. */
static void run(uint32_t ms) {
    for (uint32_t t = 0; t < ms; t += 10) {
        s_ms += 10;
        lv_timer_handler();
        if (s_ms % 100 == 0) lu_tick();
        if (s_ms % 1000 == 0) {
            werk_event_t ev[8];
            int n = werk_tick(werk_port_now(), werk_port_now_ms(), ev, 8);
            for (int i = 0; i < n; i++) {
                printf("  werk: %s %d\n", werk_event_name(ev[i].type), ev[i].id);
                lu_werk_event(&ev[i]);
            }
            lu_refresh();
        }
    }
}

static void tap(int x, int y) {
    finger.x = x; finger.y = y; finger.pressed = 1; run(60);
    finger.pressed = 0; run(300);
}

static void swipe(int x0, int y0, int x1, int y1) {
    finger.x = x0; finger.y = y0; finger.pressed = 1; run(30);
    for (int i = 1; i <= 8; i++) { finger.x = x0 + (x1 - x0) * i / 8; finger.y = y0 + (y1 - y0) * i / 8; run(20); }
    finger.pressed = 0; run(700);
}

static lv_obj_t *find_text(lv_obj_t *o, const char *text) {
    if (lv_obj_check_type(o, &lv_label_class) && strstr(lv_label_get_text(o), text) && !lv_obj_is_hidden(o))
        return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *r = find_text(lv_obj_get_child(o, (int32_t)i), text);
        if (r) return r;
    }
    return NULL;
}

static lv_obj_t *find_any(const char *text) {
    lv_obj_t *l = find_text(lv_layer_top(), text);
    return l ? l : find_text(lv_screen_active(), text);
}

static void tap_text(const char *text) {
    lv_obj_t *l = find_any(text);
    if (!l) { printf("  FAIL: no \"%s\" on screen\n", text); fails++; return; }
    lv_obj_scroll_to_view_recursive(l, LV_ANIM_OFF);
    run(50);
    lv_area_t a;
    lv_obj_get_coords(l, &a);
    tap((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

static void shot(const char *name) {
    lv_obj_invalidate(lv_screen_active());
    lv_obj_invalidate(lv_layer_top());
    lv_refr_now(NULL);
    static uint8_t rgb[W * H * 3];
    for (int i = 0; i < W * H; i++) {
        uint16_t v = (uint16_t)(screen[i] >> 8 | screen[i] << 8);
        rgb[i * 3] = (uint8_t)((v >> 11) * 255 / 31);
        rgb[i * 3 + 1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
        rgb[i * 3 + 2] = (uint8_t)((v & 31) * 255 / 31);
    }
    char path[600];
    snprintf(path, sizeof path, "%s/%s.png", outdir, name);
    if (png_write_rgb8(path, rgb, W, H) == 0) printf("  wrote %s\n", path);
    else { printf("  FAIL: write %s\n", path); fails++; }
}

/* ------------------------------------------------------------ script */

static void line(char *p) {
    while (isspace((unsigned char)*p)) p++;
    size_t l = strlen(p);
    while (l && isspace((unsigned char)p[l - 1])) p[--l] = 0;
    if (!*p || *p == '#') return;
    printf("> %s\n", p);
    char a[256], b[256];
    int x, y, z, Y, Mo, D, hh = 0, mm = 0, ss = 0;
    if (sscanf(p, "time %d-%d-%d %d:%d:%d", &Y, &Mo, &D, &hh, &mm, &ss) >= 3) {
        s_wall_base = werk_from_civil(Y, Mo, D, hh, mm, ss) - (int64_t)(s_ms / 1000);
        lu_refresh(); run(20);
    } else if (sscanf(p, "wait %d", &x) == 1) run((uint32_t)x);
    else if (sscanf(p, "tap %d %d", &x, &y) == 2) tap(x, y);
    else if (strncmp(p, "tap_text ", 9) == 0) tap_text(p + 9);
    else if (strcmp(p, "swipe left") == 0) swipe(340, 250, 60, 250);
    else if (strcmp(p, "swipe right") == 0) swipe(60, 250, 360, 250);
    else if (strcmp(p, "swipe up") == 0) swipe(205, 440, 205, 60);
    else if (strcmp(p, "swipe down") == 0) swipe(205, 60, 205, 440);
    else if (sscanf(p, "render %255s", a) == 1) shot(a);
    else if (sscanf(p, "open %255s", a) == 1) { ow_app_open(ow_app_find(a), 0); run(300); }
    else if (strcmp(p, "home") == 0) { lu_home(); run(200); }
    else if (sscanf(p, "show %255s", a) == 1) {
        int t = !strcmp(a, "apps") ? OW_TILE_APPS : !strcmp(a, "control") ? OW_TILE_CONTROL
              : !strcmp(a, "activity") ? OW_TILE_ACTIVITY : !strcmp(a, "notes") ? OW_TILE_NOTES : OW_TILE_FACE;
        ow_ui_show(t); run(200);
    } else if (strncmp(p, "notify ", 7) == 0) {
        char *s1 = p + 7, *s2 = strchr(s1, '|'), *s3 = s2 ? strchr(s2 + 1, '|') : NULL;
        if (s2 && s3) { *s2 = *s3 = 0; werk_notify_post(werk_port_now(), s1, s2 + 1, s3 + 1); }
    } else if (sscanf(p, "weather %d %d %255[^\n]", &x, &y, a) == 3) {
        werk_weather_t w = { .temp_c10 = (int16_t)(x * 10), .code = (int16_t)y, .hi_c10 = (int16_t)(x * 10 + 20),
                             .lo_c10 = (int16_t)(x * 10 - 40), .humidity = 70, .updated = werk_port_now(), .ndays = 4 };
        snprintf(w.city, sizeof w.city, "%.31s", a);
        static const int16_t c[4] = { 2, 61, 3, 71 };
        for (int i = 0; i < 4; i++) { w.days[i].code = c[i]; w.days[i].hi_c10 = (int16_t)(80 - 20 * i); w.days[i].lo_c10 = (int16_t)(20 - 10 * i); }
        werk_weather_set(&w);
    } else if (sscanf(p, "steps %d", &x) == 1) werk_health_steps(werk_port_now(), (uint32_t)x);
    else if (sscanf(p, "hr %d", &x) == 1) werk_health_heart_rate(werk_port_now(), (uint16_t)x);
    else if (sscanf(p, "set %255s %255s", a, b) == 2) {
        bool ok = isdigit((unsigned char)b[0]) ? werk_settings_set_int(a, atoi(b)) : werk_settings_set_str(a, b);
        if (!ok) { printf("  FAIL: set\n"); fails++; }
    } else if (sscanf(p, "alarm %d %d %d %255[^\n]", &x, &y, &z, a) >= 3) werk_alarm_add(x, y, (uint8_t)z, a);
    else if (sscanf(p, "timer %d", &x) == 1) werk_timer_start((uint64_t)x * 1000, werk_port_now_ms());
    else if (sscanf(p, "link %d %d", &x, &y) >= 1) { sim_link = x; sim_passkey = (uint32_t)(x == LU_LINK_PASSKEY ? y : 0); lu_link_changed(); run(200); }
    else if (sscanf(p, "music %d %d %255[^|]|%255[^\n]", &x, &y, a, b) == 4) { lu_set_music(a, b, x, y); run(100); }
    else if (sscanf(p, "find %d", &x) == 1) { lu_find(x); run(200); }
    else if (strncmp(p, "expect_text ", 12) == 0) {
        if (find_any(p + 12)) printf("  ok\n"); else { printf("  FAIL: \"%s\" not shown\n", p + 12); fails++; }
    } else if (sscanf(p, "expect_app %255s", a) == 1) {
        const ow_app *t = ow_app_top();
        const char *id = t ? t->id : "-";
        if (!strcmp(id, a)) printf("  ok\n"); else { printf("  FAIL: top app is %s\n", id); fails++; }
    } else { printf("  FAIL: unknown command\n"); fails++; }
}

int main(int argc, char **argv) {
    if (argc != 3) { fprintf(stderr, "usage: %s <script> <out-dir>\n", argv[0]); return 2; }
    outdir = argv[2];
    snprintf(root, sizeof root, "%s/root", outdir);
    werk_reset_all();
    werk_settings_set_str("language", "de");
    s_wall_base = werk_from_civil(2026, 12, 3, 10, 8, 30);

    lv_init();
    lv_tick_set_cb(tick_cb);
    lv_display_t *disp = lv_display_create(W, H);
    static uint8_t buf[W * 40 * 2];
    lv_display_set_buffers(disp, buf, NULL, sizeof buf, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush);
    lv_indev_t *in = lv_indev_create();
    lv_indev_set_type(in, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(in, read_finger);

    lu_start();
    run(500);

    FILE *f = fopen(argv[1], "r");
    if (!f) { perror(argv[1]); return 2; }
    char l[512];
    while (fgets(l, sizeof l, f)) line(l);
    fclose(f);
    lv_mem_monitor_t mon;
    lv_mem_monitor(&mon);
    printf("== lu_sim: LVGL heap %u of %u B used (64-bit host), %d failure(s)\n",
           (unsigned)(mon.total_size - mon.free_size), (unsigned)mon.total_size, fails);
    return fails ? 1 : 0;
}
