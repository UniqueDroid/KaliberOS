/**
 * jw.ui — reference native module.
 *
 * Registered per context only if the board has a display capability AND the
 * manifest doesn't need a permission for it (UI is always allowed). Serves
 * as the template for jw.net / jw.storage / jw.sensors, which additionally
 * check manifest permissions before being registered at all.
 *
 * Rendering model: apps draw into the canonical framebuffer via primitives;
 * the launcher blits + updates after JS_HOOK_ON_RENDER returns. E-ink and
 * AMOLED boards share the same API; disp_kind decides the fb format.
 */
#include <string.h>
#include "esp_log.h"
#include "board_hal/board.h"
#include "unruh/engine.h"
#include "quickjs.h"
#include "gfx/text.h"
#include "gfx/draw.h"

static const char *TAG = "jw.ui";

/* Owned by the launcher, injected via jw_ui_bind_fb() - once per stripe
 * on a striped board (docs/design/display-regions.md), rebound between
 * onRender() calls without the app ever knowing: app code always uses
 * panel-absolute x/y, s_gfx_ctx's origin_y/height do the clipping. For a
 * non-striped board this is called once per frame, same as before
 * gfx_ctx_t existed. */
static gfx_ctx_t s_gfx_ctx;
static bool      s_dirty;

void jw_ui_bind_fb(const gfx_ctx_t *ctx) { s_gfx_ctx = *ctx; }
bool jw_ui_take_dirty(void) { bool d = s_dirty; s_dirty = false; return d; }

/* ------------------------------------------------------------ primitives */

static JSValue ui_clear(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    /* Clears only the current stripe, not the whole panel - matches
     * board_fb_size() (one stripe's worth on a striped board) and is
     * exactly what a fresh onRender() call for this stripe should do:
     * memset the buffer it's actually about to draw into, nothing more. */
    if (s_gfx_ctx.fb) memset(s_gfx_ctx.fb, 0xFF, board_fb_size());   /* white on e-ink */
    s_dirty = true;
    return JS_UNDEFINED;
}

/* Defined below with the wave-A additions; text() needs them. */
typedef struct { const gfx_font_t *font; int scale; uint16_t color; int align; gfx_size_t named; } text_opts_t;
static text_opts_t text_opts(JSContext *ctx, int argc, JSValueConst *argv, int i);

/* text(x, y, str, scale?) - the original form, unchanged - or
 * text(x, y, str, {size, scale, color, align}). With align "center"/
 * "right", x is the anchor, not the left edge. */
static JSValue ui_text(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    int32_t x = 0, y = 0;
    if (argc < 3) return JS_ThrowTypeError(ctx, "text(x, y, str, scaleOrOptions?)");
    JS_ToInt32(ctx, &x, argv[0]);
    JS_ToInt32(ctx, &y, argv[1]);
    const char *s = JS_ToCString(ctx, argv[2]);
    if (!s) return JS_EXCEPTION;
    text_opts_t o = text_opts(ctx, argc, argv, 3);
    /* A named size with scale 1 goes to the antialiased backend if the
     * board has one (gfx/text.h); scaled or legacy calls stay bitmap. */
    const gfx_font_backend_t *be = (o.named && o.scale == 1) ? gfx_font_backend() : NULL;
    int w = be ? be->width(s, o.named) : gfx_text_width(s, o.scale, o.font);
    if (o.align == 1) x -= w / 2;
    else if (o.align == 2) x -= w;
    gfx_ctx_t g = s_gfx_ctx;
    g.color = o.color;
    if (g.fb) {
        if (be) be->draw(&g, (int)x, (int)y, s, o.named, o.color);
        else if (o.font) gfx_draw_text_font(&g, (int)x, (int)y, s, o.scale, o.font);
        else gfx_draw_text(&g, (int)x, (int)y, s, o.scale);
    }
    ESP_LOGD(TAG, "text(%d,%d) x%d: %s", (int)x, (int)y, o.scale, s);
    JS_FreeCString(ctx, s);
    s_dirty = true;
    return JS_UNDEFINED;
}

static JSValue ui_invalidate(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)ctx; (void)t; (void)argc; (void)argv;
    s_dirty = true;
    return JS_UNDEFINED;
}

/* ---------------------------------------------- shapes + color (wave A)
 *
 * Colors are 0xRRGGBB numbers in JS (the openWatchOS fillRect convention,
 * hellowatch3 APP-FORMAT.md §4), converted to the panel's format here -
 * an e-ink board thresholds them, an app never needs to know which panel
 * it runs on. An omitted color argument means "the current ink", which
 * jw.ui.color() sets and which starts as black - matching clear()'s white
 * background, so every app written before colors existed (hello, the
 * selftests) renders exactly as before. A dark AMOLED UI opts in with
 * fill(0x000000) + color(0xFFFFFF). Reset on every engine install. */

static uint16_t s_ink;
static bool     s_ink_set;

static uint16_t default_ink(void) { return s_ink_set ? s_ink : 0x0000; }

/* argv[i] as 0xRRGGBB if present and a number, else the current ink. */
static uint16_t arg_color(JSContext *ctx, int argc, JSValueConst *argv, int i) {
    if (i < argc && JS_IsNumber(argv[i])) {
        uint32_t rgb = 0;
        JS_ToUint32(ctx, &rgb, argv[i]);
        return gfx_rgb(rgb & 0xFFFFFF);
    }
    return default_ink();
}

static gfx_ctx_t with_color(uint16_t c) { gfx_ctx_t g = s_gfx_ctx; g.color = c; return g; }

static int32_t arg_i(JSContext *ctx, int argc, JSValueConst *argv, int i, int32_t def) {
    int32_t v = def;
    if (i < argc && !JS_IsUndefined(argv[i])) JS_ToInt32(ctx, &v, argv[i]);
    return v;
}

/* color(0xRRGGBB) sets the ink for every following call that omits a
 * color; color() with no argument resets to the panel default. */
static JSValue ui_color(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 1 || JS_IsUndefined(argv[0])) { s_ink_set = false; return JS_UNDEFINED; }
    s_ink = arg_color(ctx, argc, argv, 0);
    s_ink_set = true;
    return JS_UNDEFINED;
}

/* fill(color?) - whole panel (the current stripe of it). */
static JSValue ui_fill(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    gfx_ctx_t g = with_color(arg_color(ctx, argc, argv, 0));
    if (g.fb) gfx_fill(&g);
    s_dirty = true;
    return JS_UNDEFINED;
}

/* rect(x, y, w, h, color?, filled = true, radius = 0) */
static JSValue ui_rect(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 4) return JS_ThrowTypeError(ctx, "rect(x, y, w, h, color?, filled?, radius?)");
    int x = arg_i(ctx, argc, argv, 0, 0), y = arg_i(ctx, argc, argv, 1, 0);
    int w = arg_i(ctx, argc, argv, 2, 0), h = arg_i(ctx, argc, argv, 3, 0);
    bool filled = argc < 6 || JS_IsUndefined(argv[5]) || JS_ToBool(ctx, argv[5]);
    int r = arg_i(ctx, argc, argv, 6, 0);
    gfx_ctx_t g = with_color(arg_color(ctx, argc, argv, 4));
    if (g.fb) {
        if (!filled) gfx_draw_rect(&g, x, y, w, h);
        else if (r > 0) gfx_fill_round_rect(&g, x, y, w, h, r);
        else gfx_fill_rect(&g, x, y, w, h);
    }
    s_dirty = true;
    return JS_UNDEFINED;
}

/* circle(cx, cy, r, color?, filled = true) */
static JSValue ui_circle(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 3) return JS_ThrowTypeError(ctx, "circle(cx, cy, r, color?, filled?)");
    int cx = arg_i(ctx, argc, argv, 0, 0), cy = arg_i(ctx, argc, argv, 1, 0);
    int r = arg_i(ctx, argc, argv, 2, 0);
    bool filled = argc < 5 || JS_IsUndefined(argv[4]) || JS_ToBool(ctx, argv[4]);
    gfx_ctx_t g = with_color(arg_color(ctx, argc, argv, 3));
    if (g.fb) { if (filled) gfx_fill_circle(&g, cx, cy, r); else gfx_draw_circle(&g, cx, cy, r); }
    s_dirty = true;
    return JS_UNDEFINED;
}

/* arc(cx, cy, r, thickness, fromDeg, toDeg, color?) - 0° = 12 o'clock */
static JSValue ui_arc(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 6) return JS_ThrowTypeError(ctx, "arc(cx, cy, r, thickness, from, to, color?)");
    gfx_ctx_t g = with_color(arg_color(ctx, argc, argv, 6));
    if (g.fb) gfx_draw_arc(&g, arg_i(ctx, argc, argv, 0, 0), arg_i(ctx, argc, argv, 1, 0),
                           arg_i(ctx, argc, argv, 2, 0), arg_i(ctx, argc, argv, 3, 1),
                           arg_i(ctx, argc, argv, 4, 0), arg_i(ctx, argc, argv, 5, 0));
    s_dirty = true;
    return JS_UNDEFINED;
}

/* line(x0, y0, x1, y1, color?) */
static JSValue ui_line(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 4) return JS_ThrowTypeError(ctx, "line(x0, y0, x1, y1, color?)");
    gfx_ctx_t g = with_color(arg_color(ctx, argc, argv, 4));
    if (g.fb) gfx_draw_line(&g, arg_i(ctx, argc, argv, 0, 0), arg_i(ctx, argc, argv, 1, 0),
                            arg_i(ctx, argc, argv, 2, 0), arg_i(ctx, argc, argv, 3, 0));
    s_dirty = true;
    return JS_UNDEFINED;
}

/* Font by role name - the same role vocabulary Cadran faces use
 * (cadran-watchface-engine.md §5a): small = 8x8, medium = 16, large = 32,
 * digits = the big time font (0-9 and ':' only). */
static const gfx_font_t *font_by_name(const char *n) {
    if (!n) return NULL;
    if (strcmp(n, "medium") == 0) return &gfx_font_16;
    if (strcmp(n, "large") == 0)  return &gfx_font_32;
    if (strcmp(n, "digits") == 0) return &gfx_font_time_large;
    return NULL;   /* "small" and anything unknown: built-in 8x8 */
}

/* 4th argument of text()/textWidth(): a number (legacy scale) or an
 * options object {size, scale, color, align: "left"|"center"|"right"}. */
static text_opts_t text_opts(JSContext *ctx, int argc, JSValueConst *argv, int i) {
    text_opts_t o = { NULL, 1, default_ink(), 0, 0 };
    if (i >= argc || JS_IsUndefined(argv[i])) return o;
    if (JS_IsNumber(argv[i])) { int32_t s = 1; JS_ToInt32(ctx, &s, argv[i]); o.scale = s; return o; }
    if (!JS_IsObject(argv[i])) return o;
    JSValue v = JS_GetPropertyStr(ctx, argv[i], "size");
    if (JS_IsString(v)) {
        const char *n = JS_ToCString(ctx, v);
        o.font = font_by_name(n);
        o.named = !n ? 0 : !strcmp(n, "small") ? GFX_SIZE_SMALL : !strcmp(n, "medium") ? GFX_SIZE_MEDIUM
                : !strcmp(n, "large") ? GFX_SIZE_LARGE : !strcmp(n, "digits") ? GFX_SIZE_DIGITS : 0;
        JS_FreeCString(ctx, n);
    }
    JS_FreeValue(ctx, v);
    v = JS_GetPropertyStr(ctx, argv[i], "scale");
    if (JS_IsNumber(v)) { int32_t s = 1; JS_ToInt32(ctx, &s, v); o.scale = s; }
    JS_FreeValue(ctx, v);
    v = JS_GetPropertyStr(ctx, argv[i], "color");
    if (JS_IsNumber(v)) { uint32_t rgb = 0; JS_ToUint32(ctx, &rgb, v); o.color = gfx_rgb(rgb & 0xFFFFFF); }
    JS_FreeValue(ctx, v);
    v = JS_GetPropertyStr(ctx, argv[i], "align");
    if (JS_IsString(v)) {
        const char *a = JS_ToCString(ctx, v);
        if (a && strcmp(a, "center") == 0) o.align = 1;
        else if (a && strcmp(a, "right") == 0) o.align = 2;
        JS_FreeCString(ctx, a);
    }
    JS_FreeValue(ctx, v);
    if (o.scale < 1) o.scale = 1;
    if (o.scale > 16) o.scale = 16;
    return o;
}

static JSValue ui_text_width(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 1) return JS_NewInt32(ctx, 0);
    const char *s = JS_ToCString(ctx, argv[0]);
    if (!s) return JS_EXCEPTION;
    text_opts_t o = text_opts(ctx, argc, argv, 1);
    const gfx_font_backend_t *be = (o.named && o.scale == 1) ? gfx_font_backend() : NULL;
    int w = be ? be->width(s, o.named) : gfx_text_width(s, o.scale, o.font);
    JS_FreeCString(ctx, s);
    return JS_NewInt32(ctx, w);
}

static JSValue ui_width(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    return JS_NewInt32(ctx, board_get()->caps.disp_w);
}

static JSValue ui_height(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    return JS_NewInt32(ctx, board_get()->caps.disp_h);
}

static JSValue ui_is_color(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    return JS_NewBool(ctx, board_get()->caps.disp_kind != DISP_EINK_1BIT);
}

/* ------------------------------------------------------------- install */

static int install(js_engine_t *e, void *ctx_opaque) {
    (void)e;
    JSContext *ctx = ctx_opaque;
    s_ink_set = false;     /* ink doesn't leak from one app into the next */
    JSValue g  = JS_GetGlobalObject(ctx);
    JSValue jw = JS_GetPropertyStr(ctx, g, "jw");
    JSValue ui = JS_NewObject(ctx);

    JS_SetPropertyStr(ctx, ui, "clear",
        JS_NewCFunction(ctx, ui_clear, "clear", 0));
    JS_SetPropertyStr(ctx, ui, "text",
        JS_NewCFunction(ctx, ui_text, "text", 3));
    JS_SetPropertyStr(ctx, ui, "invalidate",
        JS_NewCFunction(ctx, ui_invalidate, "invalidate", 0));
    static const JSCFunctionListEntry more[] = {
        JS_CFUNC_DEF("color", 1, ui_color),
        JS_CFUNC_DEF("fill", 1, ui_fill),
        JS_CFUNC_DEF("rect", 7, ui_rect),
        JS_CFUNC_DEF("circle", 5, ui_circle),
        JS_CFUNC_DEF("arc", 7, ui_arc),
        JS_CFUNC_DEF("line", 5, ui_line),
        JS_CFUNC_DEF("textWidth", 2, ui_text_width),
        JS_CFUNC_DEF("width", 0, ui_width),
        JS_CFUNC_DEF("height", 0, ui_height),
        JS_CFUNC_DEF("isColor", 0, ui_is_color),
    };
    JS_SetPropertyFunctionList(ctx, ui, more, sizeof more / sizeof more[0]);

    JS_SetPropertyStr(ctx, jw, "ui", ui);
    JS_FreeValue(ctx, jw);
    JS_FreeValue(ctx, g);
    return 0;
}

const js_module_def_t jw_ui_module = { .name = "jw_ui", .install = install };
