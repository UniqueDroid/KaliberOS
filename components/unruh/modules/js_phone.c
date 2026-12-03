/**
 * jw.phone - an app's own line to its phone part (permission "phone",
 * docs/concept/bruecke-protocol.md §7). send(text) goes out on the
 * app:<this app's id> channel - an app can only ever reach its own
 * companion script, never another app's. Incoming text arrives as
 * onEvent({type: "message", body}) (launcher.c). Same 200-byte limit as
 * openWatchOS, so .oapps companion scripts work unchanged.
 */
#include <string.h>
#include "unruh/engine.h"
#include "quickjs.h"
#include "bruecke/bruecke.h"

#define PHONE_MSG_MAX 200

const char *jw_werk_app_id(void);   /* js_werk.c */

static JSValue ph_send(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t;
    if (argc < 1) return JS_FALSE;
    size_t len = 0;
    const char *s = JS_ToCStringLen(ctx, &len, argv[0]);
    if (!s) return JS_EXCEPTION;
    bool ok = false;
    if (len <= PHONE_MSG_MAX) {
        char ch[80];
        strcpy(ch, "app:");
        strncat(ch, jw_werk_app_id(), sizeof ch - 5);
        ok = bruecke_send(ch, s, len);
    }
    JS_FreeCString(ctx, s);
    return JS_NewBool(ctx, ok);
}

static JSValue ph_connected(JSContext *ctx, JSValueConst t, int argc, JSValueConst *argv) {
    (void)t; (void)argc; (void)argv;
    return JS_NewBool(ctx, bruecke_connected());
}

static const JSCFunctionListEntry FNS[] = {
    JS_CFUNC_DEF("send", 1, ph_send),
    JS_CFUNC_DEF("connected", 0, ph_connected),
    JS_PROP_INT32_DEF("MAX", PHONE_MSG_MAX, 0),
};

static int install(js_engine_t *e, void *c) {
    (void)e;
    JSContext *ctx = c;
    JSValue g = JS_GetGlobalObject(ctx), jw = JS_GetPropertyStr(ctx, g, "jw"), o = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, o, FNS, sizeof FNS / sizeof FNS[0]);
    JS_SetPropertyStr(ctx, jw, "phone", o);
    JS_FreeValue(ctx, jw);
    JS_FreeValue(ctx, g);
    return 0;
}

const js_module_def_t jw_phone_module = { .name = "jw_phone", .install = install };
