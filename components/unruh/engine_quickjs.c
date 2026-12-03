/**
 * Unruh backend: QuickJS.
 *
 * Requires the quickjs component (see components/unruh/CMakeLists.txt and
 * README "Engine einbinden"). Heap goes to PSRAM when available; hard
 * memory limit and a wall-clock interrupt handler make hostile apps fail
 * as JS errors instead of watchdog resets.
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <stdbool.h>
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_log.h"

#include "board_hal/board.h"
#include "unruh/engine.h"
#include "quickjs.h"

static const char *TAG = "unruh.qjs";

struct js_engine {
    JSRuntime  *rt;
    JSContext  *ctx;
    JSValue     app_obj;          /* object passed to global App({...})     */
    js_limits_t lim;
    int64_t     hook_deadline_us; /* 0 = no budget active                   */
    bool        timed_out;        /* set by interrupt_handler, see below    */
    char        err[160];
    /* Timer wheel: a fixed table, not a heap - JS_MAX_TIMERS is plenty for
     * a watch app and keeps a runaway setInterval loop from allocating. */
    struct {
        int32_t  id;              /* 0 = free slot                          */
        int64_t  due_us;
        uint32_t interval_ms;     /* 0 = one-shot (setTimeout)              */
        JSValue  cb;
    } timers[16];
    int32_t     next_timer_id;
};

#define JS_MAX_TIMERS   16
#define JS_MIN_TIMER_MS 20        /* floor: an interval can't spin the CPU */

/* ------------------------------------------------------- allocator hooks */

/*
 * quickjs-ng's JSMallocFunctions hooks take a plain `void *opaque` (the
 * pointer passed as JS_NewRuntime2's second argument, unused here), not a
 * `JSMallocState *` - that type is Bellard quickjs/an older API, not
 * exposed by quickjs.h here. js_malloc_usable_size maps onto
 * heap_caps_get_allocated_size() for exact engine memory accounting
 * instead of falling back to the requested size.
 */
static inline uint32_t kb_caps(void) {
    return board_get()->caps.has_psram ? MALLOC_CAP_SPIRAM : MALLOC_CAP_DEFAULT;
}

static void *psram_calloc(void *opaque, size_t count, size_t size) {
    (void)opaque;
    return heap_caps_calloc(count, size, kb_caps());
}
static void *psram_malloc(void *opaque, size_t size) {
    (void)opaque;
    return heap_caps_malloc(size, kb_caps());
}
static void psram_free(void *opaque, void *ptr) { (void)opaque; heap_caps_free(ptr); }
static void *psram_realloc(void *opaque, void *ptr, size_t size) {
    (void)opaque;
    return heap_caps_realloc(ptr, size, kb_caps());
}
static size_t psram_usable_size(const void *ptr) {
    return ptr ? heap_caps_get_allocated_size((void *)ptr) : 0;
}

static const JSMallocFunctions kb_malloc_fns = {
    .js_calloc             = psram_calloc,
    .js_malloc             = psram_malloc,
    .js_free               = psram_free,
    .js_realloc            = psram_realloc,
    .js_malloc_usable_size = psram_usable_size,
};

/* --------------------------------------------------- interrupt (budget) */

static int interrupt_handler(JSRuntime *rt, void *opaque) {
    js_engine_t *e = opaque;
    (void)rt;
    if (e->hook_deadline_us && esp_timer_get_time() > e->hook_deadline_us) {
        /* quickjs.c's own interrupt-check path (JS_ThrowInternalError(ctx,
         * "interrupted")) hardcodes the exception message - it does NOT
         * use e->err, so js_call_hook
         * can't tell a budget timeout apart from any other exception by
         * inspecting the thrown message text. Flag it out-of-band instead;
         * verified against real hardware (budget-hog test complication,
         * 01.09.2026) that this path is actually reachable and that a
         * string-match on the exception text never fires. */
        e->timed_out = true;
        return 1; /* abort execution -> JS_ERR_TIMEOUT, see js_call_hook */
    }
    return 0;
}

/* ------------------------------------------------------- global App(...) */

static JSValue js_global_App(JSContext *ctx, JSValueConst this_val,
                             int argc, JSValueConst *argv) {
    (void)this_val;
    js_engine_t *e = JS_GetContextOpaque(ctx);
    if (argc < 1 || !JS_IsObject(argv[0]))
        return JS_ThrowTypeError(ctx, "App() expects a lifecycle object");
    JS_FreeValue(ctx, e->app_obj);
    e->app_obj = JS_DupValue(ctx, argv[0]);
    return JS_UNDEFINED;
}

/* ----------------------------------------------------------- timer wheel */

/* setTimeout(cb, ms) / setInterval(cb, ms) -> id (magic: 1 = interval).
 * Returns 0 - never a valid id - if the table is full, instead of
 * throwing: a watch app that loses a timer should degrade, not die. */
static JSValue js_set_timer(JSContext *ctx, JSValueConst this_val,
                            int argc, JSValueConst *argv, int magic) {
    (void)this_val;
    js_engine_t *e = JS_GetContextOpaque(ctx);
    if (argc < 1 || !JS_IsFunction(ctx, argv[0]))
        return JS_ThrowTypeError(ctx, "timer callback must be a function");
    int32_t ms = 0;
    if (argc >= 2 && JS_ToInt32(ctx, &ms, argv[1])) return JS_EXCEPTION;
    if (ms < JS_MIN_TIMER_MS) ms = JS_MIN_TIMER_MS;
    for (int i = 0; i < JS_MAX_TIMERS; i++) {
        if (e->timers[i].id) continue;
        if (++e->next_timer_id <= 0) e->next_timer_id = 1;
        e->timers[i].id = e->next_timer_id;
        e->timers[i].due_us = esp_timer_get_time() + (int64_t)ms * 1000;
        e->timers[i].interval_ms = magic ? (uint32_t)ms : 0;
        e->timers[i].cb = JS_DupValue(ctx, argv[0]);
        return JS_NewInt32(ctx, e->timers[i].id);
    }
    ESP_LOGW(TAG, "timer table full (%d)", JS_MAX_TIMERS);
    return JS_NewInt32(ctx, 0);
}

static void timer_free(js_engine_t *e, int i) {
    JS_FreeValue(e->ctx, e->timers[i].cb);
    e->timers[i].cb = JS_UNDEFINED;
    e->timers[i].id = 0;
}

static JSValue js_clear_timer(JSContext *ctx, JSValueConst this_val,
                              int argc, JSValueConst *argv) {
    (void)this_val;
    js_engine_t *e = JS_GetContextOpaque(ctx);
    int32_t id = 0;
    if (argc < 1 || JS_ToInt32(ctx, &id, argv[0]) || id <= 0) return JS_UNDEFINED;
    for (int i = 0; i < JS_MAX_TIMERS; i++)
        if (e->timers[i].id == id) timer_free(e, i);
    return JS_UNDEFINED;
}

/* ------------------------------------------------------------------- API */

js_engine_t *js_create(const js_limits_t *lim) {
    js_engine_t *e = calloc(1, sizeof *e);
    if (!e) return NULL;
    e->lim = *lim;

    e->rt = JS_NewRuntime2(&kb_malloc_fns, NULL);
    if (!e->rt) { free(e); return NULL; }

    JS_SetMemoryLimit(e->rt, lim->heap_limit);
    JS_SetMaxStackSize(e->rt, lim->stack_limit);
    JS_SetInterruptHandler(e->rt, interrupt_handler, e);

    e->ctx = JS_NewContext(e->rt);
    if (!e->ctx) { JS_FreeRuntime(e->rt); free(e); return NULL; }
    JS_SetContextOpaque(e->ctx, e);
    e->app_obj = JS_UNDEFINED;

    JSValue g = JS_GetGlobalObject(e->ctx);
    JS_SetPropertyStr(e->ctx, g, "App",
        JS_NewCFunction(e->ctx, js_global_App, "App", 1));
    JS_SetPropertyStr(e->ctx, g, "setTimeout",
        JS_NewCFunctionMagic(e->ctx, js_set_timer, "setTimeout", 2, JS_CFUNC_generic_magic, 0));
    JS_SetPropertyStr(e->ctx, g, "setInterval",
        JS_NewCFunctionMagic(e->ctx, js_set_timer, "setInterval", 2, JS_CFUNC_generic_magic, 1));
    JS_SetPropertyStr(e->ctx, g, "clearTimeout",
        JS_NewCFunction(e->ctx, js_clear_timer, "clearTimeout", 1));
    JS_SetPropertyStr(e->ctx, g, "clearInterval",
        JS_NewCFunction(e->ctx, js_clear_timer, "clearInterval", 1));
    /* "jw" namespace object; modules attach below it */
    JS_SetPropertyStr(e->ctx, g, "jw", JS_NewObject(e->ctx));
    JS_FreeValue(e->ctx, g);

    ESP_LOGI(TAG, "runtime up, heap budget %u kB",
             (unsigned)(lim->heap_limit / 1024));
    return e;
}

void js_destroy(js_engine_t *e) {
    if (!e) return;
    for (int i = 0; i < JS_MAX_TIMERS; i++) if (e->timers[i].id) timer_free(e, i);
    JS_FreeValue(e->ctx, e->app_obj);
    JS_FreeContext(e->ctx);
    JS_FreeRuntime(e->rt);
    free(e);
}

js_status_t js_register_module(js_engine_t *e, const js_module_def_t *def) {
    return def->install(e, e->ctx) == 0 ? JS_OK : JS_ERR_INTERNAL;
}

js_status_t js_load_app(js_engine_t *e, const uint8_t *bytecode, size_t len) {
    JSValue obj = JS_ReadObject(e->ctx, bytecode, len, JS_READ_OBJ_BYTECODE);
    if (JS_IsException(obj)) goto exc;
    JSValue ret = JS_EvalFunction(e->ctx, obj);  /* consumes obj */
    if (JS_IsException(ret)) goto exc;
    JS_FreeValue(e->ctx, ret);
    /* Whether bytecode is expected to have called App({...}) is the
     * caller's business, not this function's - WatchFace({...}) bytecode
     * (js_watchface.c) is loaded through the same path and legitimately
     * never touches e->app_obj. The launcher checks js_has_app() itself
     * right after this call for its own App()-only contract. */
    return JS_OK;
exc: {
        JSValue x = JS_GetException(e->ctx);
        const char *s = JS_ToCString(e->ctx, x);
        snprintf(e->err, sizeof e->err, "%s", s ? s : "load failed");
        JS_FreeCString(e->ctx, s);
        JS_FreeValue(e->ctx, x);
        return JS_ERR_BYTECODE;
    }
}

static const char *hook_name(js_hook_t h) {
    switch (h) {
    case JS_HOOK_ON_INIT:    return "onInit";
    case JS_HOOK_ON_RESUME:  return "onResume";
    case JS_HOOK_ON_EVENT:   return "onEvent";
    case JS_HOOK_ON_RENDER:  return "onRender";
    case JS_HOOK_ON_SUSPEND: return "onSuspend";
    }
    return "?";
}

js_status_t js_call_hook(js_engine_t *e, js_hook_t hook,
                         const char *json_arg, char **out_json) {
    if (out_json) *out_json = NULL;
    JSValue fn = JS_GetPropertyStr(e->ctx, e->app_obj, hook_name(hook));
    if (!JS_IsFunction(e->ctx, fn)) {         /* optional hooks are fine */
        JS_FreeValue(e->ctx, fn);
        return JS_OK;
    }

    JSValue arg = JS_UNDEFINED;
    if (json_arg) {
        arg = JS_ParseJSON(e->ctx, json_arg, strlen(json_arg), "<arg>");
        if (JS_IsException(arg)) { JS_FreeValue(e->ctx, fn); goto exc; }
    }

    e->hook_deadline_us = esp_timer_get_time() +
                          (int64_t)e->lim.hook_budget_ms * 1000;
    e->timed_out = false;
    JSValue ret = JS_Call(e->ctx, fn, e->app_obj, json_arg ? 1 : 0, &arg);
    e->hook_deadline_us = 0;

    JS_FreeValue(e->ctx, fn);
    JS_FreeValue(e->ctx, arg);
    if (JS_IsException(ret)) goto exc;

    if (hook == JS_HOOK_ON_SUSPEND && out_json && !JS_IsUndefined(ret)) {
        JSValue js = JS_JSONStringify(e->ctx, ret, JS_UNDEFINED, JS_UNDEFINED);
        const char *s = JS_ToCString(e->ctx, js);
        if (s) *out_json = strdup(s);
        JS_FreeCString(e->ctx, s);
        JS_FreeValue(e->ctx, js);
    }
    JS_FreeValue(e->ctx, ret);
    return JS_OK;

exc: {
        JSValue x = JS_GetException(e->ctx);
        const char *s = JS_ToCString(e->ctx, x);
        js_status_t st;
        if (e->timed_out) {
            st = JS_ERR_TIMEOUT;
            e->timed_out = false;
            snprintf(e->err, sizeof e->err, "hook exceeded %lu ms budget",
                     (unsigned long)e->lim.hook_budget_ms);
        } else {
            st = JS_ERR_EXCEPTION;
            snprintf(e->err, sizeof e->err, "%s", s ? s : "exception");
        }
        JS_FreeCString(e->ctx, s);
        JS_FreeValue(e->ctx, x);
        ESP_LOGW(TAG, "%s failed: %s", hook_name(hook), e->err);
        return st;
    }
}

js_status_t js_pump_jobs(js_engine_t *e) {
    JSContext *pctx;
    int r;
    while ((r = JS_ExecutePendingJob(e->rt, &pctx)) > 0) {}
    return r < 0 ? JS_ERR_EXCEPTION : JS_OK;
}

/* Timer wheel: feeds the launcher's kb_bus receive timeout
 * (js_next_timer_ms) and runs due callbacks (js_dispatch_timers) under
 * the same per-hook wall-clock budget as lifecycle hooks - a callback
 * stuck in a loop is a JS_ERR_TIMEOUT, not a watchdog reset. */
uint32_t js_next_timer_ms(js_engine_t *e) {
    if (!e) return UINT32_MAX;
    int64_t now = esp_timer_get_time(), best = INT64_MAX;
    for (int i = 0; i < JS_MAX_TIMERS; i++)
        if (e->timers[i].id && e->timers[i].due_us < best) best = e->timers[i].due_us;
    if (best == INT64_MAX) return UINT32_MAX;
    if (best <= now) return 0;
    int64_t ms = (best - now + 999) / 1000;
    return ms > (int64_t)UINT32_MAX - 1 ? UINT32_MAX - 1 : (uint32_t)ms;
}

js_status_t js_dispatch_timers(js_engine_t *e) {
    if (!e) return JS_OK;
    int64_t now = esp_timer_get_time();
    js_status_t result = JS_OK;
    /* Snapshot which slots are due *now*: a callback that schedules a new
     * 20 ms timer must not run again inside this same dispatch pass. */
    bool due[JS_MAX_TIMERS];
    for (int i = 0; i < JS_MAX_TIMERS; i++) due[i] = e->timers[i].id && e->timers[i].due_us <= now;
    for (int i = 0; i < JS_MAX_TIMERS; i++) {
        if (!due[i] || !e->timers[i].id) continue;   /* cleared by an earlier cb */
        int32_t id = e->timers[i].id;
        JSValue cb = JS_DupValue(e->ctx, e->timers[i].cb);
        if (e->timers[i].interval_ms) {
            /* Reschedule from the planned due time (no drift), but never
             * into the past - a long stall doesn't cause a burst. */
            int64_t next = e->timers[i].due_us + (int64_t)e->timers[i].interval_ms * 1000;
            e->timers[i].due_us = next > now ? next : now + (int64_t)e->timers[i].interval_ms * 1000;
        } else {
            timer_free(e, i);
        }
        e->hook_deadline_us = esp_timer_get_time() + (int64_t)e->lim.hook_budget_ms * 1000;
        e->timed_out = false;
        JSValue ret = JS_Call(e->ctx, cb, e->app_obj, 0, NULL);
        e->hook_deadline_us = 0;
        JS_FreeValue(e->ctx, cb);
        if (JS_IsException(ret)) {
            JSValue x = JS_GetException(e->ctx);
            const char *s = JS_ToCString(e->ctx, x);
            if (e->timed_out) {
                snprintf(e->err, sizeof e->err, "timer %ld exceeded %lu ms budget",
                         (long)id, (unsigned long)e->lim.hook_budget_ms);
                result = JS_ERR_TIMEOUT;
                e->timed_out = false;
            } else {
                snprintf(e->err, sizeof e->err, "timer %ld: %s", (long)id, s ? s : "exception");
                if (result == JS_OK) result = JS_ERR_EXCEPTION;
            }
            JS_FreeCString(e->ctx, s);
            JS_FreeValue(e->ctx, x);
            ESP_LOGW(TAG, "%s", e->err);
            /* A throwing interval would throw forever - drop it. */
            for (int k = 0; k < JS_MAX_TIMERS; k++) if (e->timers[k].id == id) timer_free(e, k);
        }
        JS_FreeValue(e->ctx, ret);
        if (result == JS_ERR_TIMEOUT) break;
    }
    js_pump_jobs(e);
    return result;
}

const char *js_last_error(js_engine_t *e) { return e->err; }

/* Whether the loaded bytecode called the global App({...}) - the
 * launcher's own contract, checked right after js_load_app(). Not every
 * consumer of js_load_app() needs this (see its comment) - WatchFace()
 * bytecode has the equivalent check on its own object in js_watchface.c. */
bool js_has_app(js_engine_t *e) { return JS_IsObject(e->app_obj); }

size_t js_mem_used(js_engine_t *e) {
    JSMemoryUsage u;
    JS_ComputeMemoryUsage(e->rt, &u);
    return (size_t)u.memory_used_size;
}
