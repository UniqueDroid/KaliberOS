/**
 * Kaliber host simulator - runs a Complication through the real engine
 * code (unruh/engine_quickjs.c + jw.ui + the Werk modules + Werk itself)
 * on a desktop, renders PNGs. No ESP-IDF, no hardware.
 *
 *   tools/sim/build.sh
 *   tools/sim/out/kaliber_sim <app-dir> <script> <out-dir>
 *
 * <app-dir> holds app.js + manifest.json (an atelier source folder).
 * The script drives the clock and input, one command per line:
 *
 *   time 2026-12-03 09:41:00   set the local wall clock
 *   wait <ms>                  advance time; runs JS timers and werk_tick
 *   tap <x> <y>                {"type":"tap","x":..,"y":..} to onEvent
 *   swipe up|down|left|right   {"type":"swipe","dir":..}
 *   button <id>                {"type":"button","id":..}
 *   render <name>              all stripes -> <out-dir>/<name>.png
 *   notify <app>|<title>|<body>
 *   weather <temp> <code> <city>
 *   steps <raw-counter>
 *   set <key> <value>          werk setting (int or string)
 *   alarm <h> <m> <days> <label>
 *   expect <js-expression>     evaluated in the app; fails the run if falsy
 *   # comment
 *
 * Rendering is per stripe, exactly like the launcher on the C6
 * (stripe_lines = 32): onRender() runs once per 32-line band, so an app
 * that only works with one full-frame call fails here too.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "board_hal/board.h"
#include "unruh/engine.h"
#include "gfx/text.h"
#include "quickjs.h"
#include "werk/werk.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "../host_render/png_write.h"

/* ------------------------------------------------------------- board */

#define W 410
#define H 502
#define STRIPE 32
#define SIM_HEAP_FACTOR 2

static const power_ops_t    s_power;
static const sensor_ops_t   s_sensors;
static const vibrator_ops_t s_vib;

static const board_desc_t s_board = {
    .name = "waveshare_c6_amoled (sim)",
    .power = &s_power, .sensors = &s_sensors, .vibrator = &s_vib,
    .caps = { .js_heap_budget = 96 * 1024, .js_task_stack = 32 * 1024,
              .disp_w = W, .disp_h = H, .disp_kind = DISP_AMOLED_RGB565,
              .stripe_lines = STRIPE },
};

const board_desc_t *board_get(void) { return &s_board; }
size_t board_fb_size(void) { return (size_t)W * STRIPE * 2; }

/* ------------------------------------------------------------- clock */

static int64_t s_us;               /* monotonic, since "boot"           */
static int64_t s_wall_base;        /* local secs at s_us == 0           */

int64_t  esp_timer_get_time(void) { return s_us; }
int64_t  werk_port_now(void) { return s_wall_base + s_us / 1000000; }
uint64_t werk_port_now_ms(void) { return (uint64_t)(s_us / 1000); }

/* ----------------------------------------------------------- modules */

extern const js_module_def_t jw_ui_module, jw_alarm_module, jw_chrono_module,
    jw_notify_module, jw_health_module, jw_settings_module, jw_weather_module,
    jw_i18n_module;
void jw_ui_bind_fb(const gfx_ctx_t *ctx);
bool jw_ui_take_dirty(void);
void jw_werk_bind_app(const char *id);

/* jw.device stand-in: the real one needs esp_timer callbacks. */
static JSValue sim_vib(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)ctx; (void)t; (void)argc; (void)argv;
    printf("  [vibrate]\n");
    return JS_UNDEFINED;
}
static JSValue sim_vibrator(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "start", JS_NewCFunction(ctx, sim_vib, "start", 0));
    JS_SetPropertyStr(ctx, o, "stop", JS_NewCFunction(ctx, sim_vib, "stop", 0));
    return o;
}
static int install_device(js_engine_t *e, void *c) {
    (void)e;
    JSContext *ctx = c;
    JSValue g = JS_GetGlobalObject(ctx), jw = JS_GetPropertyStr(ctx, g, "jw"), d = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, d, "Vibrator", JS_NewCFunction(ctx, sim_vibrator, "Vibrator", 0));
    JS_SetPropertyStr(ctx, jw, "device", d);
    JS_FreeValue(ctx, jw); JS_FreeValue(ctx, g);
    return 0;
}
static const js_module_def_t sim_device_module = { "jw_device", install_device };

/* --------------------------------------------------------------- app */

static js_engine_t *s_eng;
static int          s_fails;
static const char  *s_out;

static char *read_file(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *b = malloc((size_t)n + 1);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { free(b); fclose(f); return NULL; }
    b[n] = '\0';
    fclose(f);
    if (len) *len = (size_t)n;
    return b;
}

/* Compile like atelier pack does (source -> bytecode in a throwaway
 * runtime), then load through the engine's real bytecode path. */
static uint8_t *compile(const char *src, size_t len, const char *name, size_t *out_len) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue obj = JS_Eval(ctx, src, len, name, JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    uint8_t *bc = NULL;
    if (JS_IsException(obj)) {
        JSValue x = JS_GetException(ctx);
        const char *s = JS_ToCString(ctx, x);
        fprintf(stderr, "compile error: %s\n", s ? s : "?");
        JS_FreeCString(ctx, s);
        JS_FreeValue(ctx, x);
    } else {
        size_t n = 0;
        uint8_t *tmp = JS_WriteObject(ctx, &n, obj, JS_WRITE_OBJ_BYTECODE);
        bc = malloc(n);
        memcpy(bc, tmp, n);
        js_free(ctx, tmp);
        *out_len = n;
        JS_FreeValue(ctx, obj);
    }
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return bc;
}

/* Permissions straight from manifest.json, with QuickJS's own JSON parser. */
static void register_modules(const char *manifest, char *id_out, size_t id_cap) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue m = JS_ParseJSON(ctx, manifest, strlen(manifest), "manifest.json");
    JSValue id = JS_GetPropertyStr(ctx, m, "id");
    const char *ids = JS_ToCString(ctx, id);
    snprintf(id_out, id_cap, "%s", ids ? ids : "");
    JS_FreeCString(ctx, ids);
    JS_FreeValue(ctx, id);
    jw_werk_bind_app(id_out);

    js_register_module(s_eng, &jw_ui_module);
    js_register_module(s_eng, &jw_i18n_module);
    JSValue perms = JS_GetPropertyStr(ctx, m, "permissions");
    int64_t n = 0;
    JS_GetLength(ctx, perms, &n);
    for (int64_t i = 0; i < n; i++) {
        JSValue p = JS_GetPropertyUint32(ctx, perms, (uint32_t)i);
        const char *ps = JS_ToCString(ctx, p);
        if (ps) {
            if (!strcmp(ps, "alarm"))         js_register_module(s_eng, &jw_alarm_module);
            else if (!strcmp(ps, "chrono"))   js_register_module(s_eng, &jw_chrono_module);
            else if (!strcmp(ps, "notify"))   js_register_module(s_eng, &jw_notify_module);
            else if (!strcmp(ps, "health"))   js_register_module(s_eng, &jw_health_module);
            else if (!strcmp(ps, "settings")) js_register_module(s_eng, &jw_settings_module);
            else if (!strcmp(ps, "weather"))  js_register_module(s_eng, &jw_weather_module);
            else if (!strcmp(ps, "device"))   js_register_module(s_eng, &sim_device_module);
            else fprintf(stderr, "  (permission '%s' not simulated)\n", ps);
        }
        JS_FreeCString(ctx, ps);
        JS_FreeValue(ctx, p);
    }
    JS_FreeValue(ctx, perms);
    JS_FreeValue(ctx, m);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static char *includes(const char *dir, const char *manifest) {
    JSRuntime *rt = JS_NewRuntime();
    JSContext *ctx = JS_NewContext(rt);
    JSValue m = JS_ParseJSON(ctx, manifest, strlen(manifest), "manifest.json");
    JSValue arr = JS_GetPropertyStr(ctx, m, "include");
    int64_t n = 0;
    JS_GetLength(ctx, arr, &n);
    char *out = calloc(1, 1);
    size_t len = 0;
    for (int64_t i = 0; i < n; i++) {
        JSValue v = JS_GetPropertyUint32(ctx, arr, (uint32_t)i);
        const char *rel = JS_ToCString(ctx, v);
        char path[512];
        snprintf(path, sizeof path, "%s/%s", dir, rel ? rel : "");
        size_t fl = 0;
        char *f = read_file(path, &fl);
        if (!f) { fprintf(stderr, "include not found: %s\n", path); s_fails++; }
        else {
            out = realloc(out, len + fl + 2);
            memcpy(out + len, f, fl);
            len += fl;
            out[len++] = '\n';
            out[len] = '\0';
            free(f);
        }
        JS_FreeCString(ctx, rel);
        JS_FreeValue(ctx, v);
    }
    JS_FreeValue(ctx, arr);
    JS_FreeValue(ctx, m);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
    return out;
}

static void hook(js_hook_t h, const char *json) {
    js_status_t st = js_call_hook(s_eng, h, json, NULL);
    if (st != JS_OK) {
        printf("  JS ERROR (%d): %s\n", st, js_last_error(s_eng));
        s_fails++;
    }
    js_pump_jobs(s_eng);
}

static void render(const char *name);

/* Like the launcher's app_render_if_dirty(): every event or timer that
 * invalidated the screen gets a full (all-stripe) render, so hit areas
 * registered while drawing are always those of the visible frame. */
static void render_if_dirty(void) { if (jw_ui_take_dirty()) render(NULL); }

static void event(const char *json) {
    printf("  event %s\n", json);
    hook(JS_HOOK_ON_EVENT, json);
    render_if_dirty();
}

/* ------------------------------------------------------------ render */

static void render(const char *name) {
    uint8_t *full = calloc(1, (size_t)W * H * 2);
    uint8_t *stripe = malloc(board_fb_size());
    for (int y0 = 0; y0 < H; y0 += STRIPE) {
        int h = y0 + STRIPE > H ? H - y0 : STRIPE;
        memset(stripe, 0xFF, board_fb_size());
        gfx_ctx_t g = { .fb = stripe, .board = &s_board, .origin_y = y0, .height = h };
        jw_ui_bind_fb(&g);
        hook(JS_HOOK_ON_RENDER, NULL);
        memcpy(full + (size_t)y0 * W * 2, stripe, (size_t)h * W * 2);
    }
    jw_ui_take_dirty();
    if (!name) { free(stripe); free(full); return; }
    uint8_t *rgb = malloc((size_t)W * H * 3);
    for (size_t i = 0; i < (size_t)W * H; i++) {
        uint16_t px = (uint16_t)(full[i * 2] << 8 | full[i * 2 + 1]);
        rgb[i * 3]     = (uint8_t)(((px >> 11) & 0x1F) * 255 / 31);
        rgb[i * 3 + 1] = (uint8_t)(((px >> 5) & 0x3F) * 255 / 63);
        rgb[i * 3 + 2] = (uint8_t)((px & 0x1F) * 255 / 31);
    }
    char path[512];
    snprintf(path, sizeof path, "%s/%s.png", s_out, name);
    if (png_write_rgb8(path, rgb, W, H) == 0) printf("  wrote %s\n", path);
    else { printf("  FAILED to write %s\n", path); s_fails++; }
    free(rgb); free(stripe); free(full);
}

/* -------------------------------------------------------------- time */

static void werk_step(void) {
    werk_event_t ev[8];
    /* The launcher feeds the pedometer each tick; here `steps` does. */
    int n = werk_tick(werk_port_now(), werk_port_now_ms(), ev, 8);
    for (int i = 0; i < n; i++) {
        char json[96];
        snprintf(json, sizeof json, "{\"type\":\"%s\",\"id\":%d}", werk_event_name(ev[i].type), ev[i].id);
        event(json);
    }
}

static void advance(int64_t ms) {
    int64_t target = s_us + ms * 1000;
    while (s_us < target) {
        uint32_t next = js_next_timer_ms(s_eng);
        int64_t to_sec = 1000000 - (s_us % 1000000);           /* werk ticks on whole seconds */
        int64_t step = (int64_t)next * 1000;
        if (next == UINT32_MAX || step > to_sec) step = to_sec;
        if (step <= 0) step = 1000;
        if (s_us + step > target) step = target - s_us;
        s_us += step;
        if (js_dispatch_timers(s_eng) != JS_OK) {
            printf("  JS ERROR in timer: %s\n", js_last_error(s_eng));
            s_fails++;
        }
        if (s_us % 1000000 == 0) werk_step();
        render_if_dirty();
    }
}

/* ------------------------------------------------------------ script */

static void expect(const char *expr) {
    /* The engine API has no eval entry point (and shouldn't grow one for
     * a test tool): send a reserved event type that the sim prelude below
     * answers by evaluating the expression inside the app. */
    char json[700];
    char esc[600];
    size_t j = 0;
    for (const char *p = expr; *p && j < sizeof esc - 2; p++) {
        if (*p == '"' || *p == '\\') esc[j++] = '\\';
        esc[j++] = *p;
    }
    esc[j] = '\0';
    snprintf(json, sizeof json, "{\"type\":\"__expect\",\"expr\":\"%s\"}", esc);
    js_status_t st = js_call_hook(s_eng, JS_HOOK_ON_EVENT, json, NULL);
    if (st != JS_OK) {
        printf("  EXPECT FAILED: %s  (%s)\n", expr, js_last_error(s_eng));
        s_fails++;
    } else {
        printf("  expect ok: %s\n", expr);
    }
}

/* Appended to every app: lets `expect` evaluate in the app's own scope
 * without adding an eval entry point to the engine. Wraps onEvent. */
static const char *SIM_PRELUDE_TAIL =
    "\n;(function(){var g=this;if(typeof __kb_app==='undefined')return;"
    "var o=__kb_app.onEvent;__kb_app.onEvent=function(ev){"
    "if(ev&&ev.type==='__expect'){var r=(0,eval)(ev.expr);"
    "if(!r)throw new Error('expectation false: '+ev.expr);return;}"
    "if(o)return o.call(this,ev);};})();\n";

/* Captures the object passed to App() so the tail above can wrap it. */
static const char *SIM_PRELUDE_HEAD =
    "var __kb_app;(function(){var A=App;App=function(o){__kb_app=o;return A(o);};})();\n";

/* ------------------------------------------------------------- boot */

static char    s_id[64];
static uint8_t *s_bc;
static size_t  s_bc_len;
static const char *s_manifest;

/* Engine up, modules per manifest, bytecode loaded, onInit - or onResume
 * with `state` (a restart, like the launcher after a sleep). */
static bool boot(const char *manifest, const char *src, size_t src_len, const char *state) {
    /* QuickJS on a 64-bit host needs roughly twice the bytes of the same
     * objects on the 32-bit RISC-V C6 (every JSValue and pointer doubles),
     * so the budget is scaled by SIM_HEAP_FACTOR. An approximation for
     * catching runaway apps, not a substitute for measuring on device. */
    js_limits_t lim = { .heap_limit = s_board.caps.js_heap_budget * SIM_HEAP_FACTOR,
                        .stack_limit = s_board.caps.js_task_stack - 12 * 1024,
                        .hook_budget_ms = 500 };
    s_eng = js_create(&lim);
    if (!s_eng) { fprintf(stderr, "js_create failed (heap limit %zu)\n", lim.heap_limit); return false; }
    s_manifest = manifest;
    register_modules(manifest, s_id, sizeof s_id);
    if (!s_bc) {
        s_bc = compile(src, src_len, s_id, &s_bc_len);
        if (!s_bc) return false;
    }
    if (js_load_app(s_eng, s_bc, s_bc_len) != JS_OK || !js_has_app(s_eng)) {
        fprintf(stderr, "load failed: %s\n", js_last_error(s_eng));
        return false;
    }
    if (state) hook(JS_HOOK_ON_RESUME, state);
    else hook(JS_HOOK_ON_INIT, NULL);
    render(NULL);   /* first frame: the launcher always draws on boot */
    return true;
}

static void restart(void) {
    char *state = NULL;
    if (js_call_hook(s_eng, JS_HOOK_ON_SUSPEND, NULL, &state) != JS_OK) {
        printf("  JS ERROR in onSuspend: %s\n", js_last_error(s_eng));
        s_fails++;
    }
    printf("  state %s\n", state ? state : "(none)");
    js_destroy(s_eng);
    s_eng = NULL;
    if (!boot(s_manifest, NULL, 0, state)) s_fails++;
    free(state);
}

static void run_line(char *line) {
    char *p = line;
    while (isspace((unsigned char)*p)) p++;
    size_t l = strlen(p);
    while (l && isspace((unsigned char)p[l - 1])) p[--l] = '\0';
    if (!*p || *p == '#') return;
    printf("> %s\n", p);
    char a[256], b[320], c[256];
    int x, y, h, m;
    if (sscanf(p, "time %d-%d-%d %d:%d:%d", &x, &y, &h, &m, &m, &m) >= 3) {
        int Y, Mo, D, hh = 0, mm = 0, ss = 0;
        sscanf(p, "time %d-%d-%d %d:%d:%d", &Y, &Mo, &D, &hh, &mm, &ss);
        s_wall_base = werk_from_civil(Y, Mo, D, hh, mm, ss) - s_us / 1000000;
    } else if (sscanf(p, "wait %d", &x) == 1) {
        advance(x);
    } else if (sscanf(p, "tap %d %d", &x, &y) == 2) {
        snprintf(a, sizeof a, "{\"type\":\"tap\",\"x\":%d,\"y\":%d}", x, y);
        event(a);
    } else if (sscanf(p, "swipe %31s", a) == 1) {
        snprintf(b, sizeof b, "{\"type\":\"swipe\",\"dir\":\"%s\"}", a);
        event(b);
    } else if (sscanf(p, "button %d", &x) == 1) {
        snprintf(a, sizeof a, "{\"type\":\"button\",\"id\":%d}", x);
        event(a);
    } else if (sscanf(p, "render %255s", a) == 1) {
        render(a);
    } else if (strncmp(p, "notify ", 7) == 0) {
        char *s1 = p + 7, *s2 = strchr(s1, '|'), *s3 = s2 ? strchr(s2 + 1, '|') : NULL;
        if (s2 && s3) { *s2 = *s3 = '\0'; werk_notify_post(werk_port_now(), s1, s2 + 1, s3 + 1); }
    } else if (sscanf(p, "weather %d %d %255[^\n]", &x, &y, a) == 3) {
        werk_weather_t w = { .temp_c10 = (int16_t)(x * 10), .code = (int16_t)y,
                             .hi_c10 = (int16_t)(x * 10 + 30), .lo_c10 = (int16_t)(x * 10 - 40),
                             .humidity = 71, .updated = werk_port_now(), .ndays = 5 };
        werk_strlcpy(w.city, a, sizeof w.city);
        static const int16_t codes[5] = { 61, 3, 0, 71, 95 };
        for (int i = 0; i < 5; i++)
            w.days[i] = (typeof(w.days[0])){ (int16_t)(x * 10 + 20 * i), (int16_t)(x * 10 - 30 - 10 * i), codes[i] };
        w.days[0].code = (int16_t)y;
        werk_weather_set(&w);
    } else if (sscanf(p, "steps %d", &x) == 1) {
        werk_health_steps(werk_port_now(), (uint32_t)x);
    } else if (sscanf(p, "set %255s %255s", a, b) == 2) {
        bool ok = isdigit((unsigned char)b[0]) || b[0] == '-'
                ? werk_settings_set_int(a, atoi(b)) : werk_settings_set_str(a, b);
        if (!ok) { printf("  set failed\n"); s_fails++; }
    } else if (sscanf(p, "alarm %d %d %d %255[^\n]", &h, &m, &x, c) >= 3) {
        if (werk_alarm_add(h, m, (uint8_t)x, c) < 0) { printf("  alarm add failed\n"); s_fails++; }
    } else if (strcmp(p, "restart") == 0) {
        restart();
    } else if (strncmp(p, "expect ", 7) == 0) {
        expect(p + 7);
    } else {
        printf("  unknown command\n");
        s_fails++;
    }
}

#ifdef KB_SIM_LU_TEXT
#include "lvgl.h"
void lu_gfx_text_install(void);
#endif

int main(int argc, char **argv) {
#ifdef KB_SIM_LU_TEXT
    lv_init();                 /* font lookups only - no display */
    lu_gfx_text_install();     /* like the C6 launcher: jw.ui text in Inter */
#endif
    if (argc != 4) {
        fprintf(stderr, "usage: %s <app-dir> <script> <out-dir>\n", argv[0]);
        return 2;
    }
    s_out = argv[3];
    char path[512];
    werk_reset_all();
    s_wall_base = werk_from_civil(2026, 12, 3, 9, 41, 0);

    snprintf(path, sizeof path, "%s/app.js", argv[1]);
    size_t src_len = 0;
    char *src = read_file(path, &src_len);
    snprintf(path, sizeof path, "%s/manifest.json", argv[1]);
    char *manifest = read_file(path, NULL);
    if (!src || !manifest) { fprintf(stderr, "need app.js + manifest.json in %s\n", argv[1]); return 2; }

    /* manifest "include": files (relative to the app dir) concatenated in
     * front of app.js - the same thing atelier pack does. */
    char *inc = includes(argv[1], manifest);
    size_t full_len = strlen(SIM_PRELUDE_HEAD) + strlen(inc) + src_len + strlen(SIM_PRELUDE_TAIL);
    char *full = malloc(full_len + 1);
    snprintf(full, full_len + 1, "%s%s%s%s", SIM_PRELUDE_HEAD, inc, src, SIM_PRELUDE_TAIL);
    free(inc);

    if (!boot(manifest, full, full_len, NULL)) return 1;
    printf("== %s (%zu B bytecode)\n", s_id, s_bc_len);

    char *script = read_file(argv[2], NULL);
    if (!script) { fprintf(stderr, "no script %s\n", argv[2]); return 2; }
    for (char *line = strtok(script, "\n"); line; line = strtok(NULL, "\n")) run_line(line);

    printf("== %s: js heap %zu B of %zu (64-bit host, budget x%d), %d failure(s)\n", s_id,
           js_mem_used(s_eng), s_board.caps.js_heap_budget * SIM_HEAP_FACTOR, SIM_HEAP_FACTOR, s_fails);
    js_destroy(s_eng);
    free(s_bc); free(full); free(src); free(manifest); free(script);
    return s_fails ? 1 : 0;
}
