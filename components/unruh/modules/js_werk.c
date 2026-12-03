/**
 * jw.alarm / jw.chrono / jw.notify / jw.health / jw.settings /
 * jw.weather / jw.i18n — JS facades over components/werk
 * (docs/concept/unification.md §4/§5).
 *
 * Same rules as jw.sensors/jw.device: each object exists only if the
 * manifest grants its permission (launcher.c registers the module or
 * doesn't); jw.i18n needs none. Within a module, the functions that
 * touch other apps' data or system state (reading every notification,
 * writing settings, pinning) are installed only for packages in the
 * reserved kaliber.system.* namespace - "permission = existence" one
 * level further down, not a runtime check an app could probe around.
 *
 * Numbers that can't be answered are null, never 0 (js-api.md §3).
 */
#include <stdio.h>
#include <string.h>
#include "unruh/engine.h"
#include "quickjs.h"
#include "werk/werk.h"
#include "werk/port.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/chrono.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "werk/i18n.h"

#define SYSTEM_PREFIX "kaliber.system."

static char s_app_id[WERK_ID_MAX];

void jw_werk_bind_app(const char *id) { werk_strlcpy(s_app_id, id ? id : "", sizeof s_app_id); }
const char *jw_werk_app_id(void) { return s_app_id; }

static bool is_system(void) { return strncmp(s_app_id, SYSTEM_PREFIX, strlen(SYSTEM_PREFIX)) == 0; }

/* ------------------------------------------------------------ helpers */

static int32_t argi(JSContext *ctx, int argc, JSValueConst *argv, int i, int32_t def) {
    int32_t v = def;
    if (i < argc && JS_IsNumber(argv[i])) JS_ToInt32(ctx, &v, argv[i]);
    return v;
}

static double argd(JSContext *ctx, int argc, JSValueConst *argv, int i, double def) {
    double v = def;
    if (i < argc && JS_IsNumber(argv[i])) JS_ToFloat64(ctx, &v, argv[i]);
    return v;
}

/* Copies a JS string argument into buf; "" if absent. */
static void args(JSContext *ctx, int argc, JSValueConst *argv, int i, char *buf, size_t cap) {
    buf[0] = '\0';
    if (i >= argc || JS_IsUndefined(argv[i]) || JS_IsNull(argv[i])) return;
    const char *s = JS_ToCString(ctx, argv[i]);
    if (s) { werk_utf8_copy(buf, s, cap); JS_FreeCString(ctx, s); }
}

static void set_i(JSContext *ctx, JSValue o, const char *k, int64_t v) {
    JS_SetPropertyStr(ctx, o, k, JS_NewInt64(ctx, v));
}
static void set_s(JSContext *ctx, JSValue o, const char *k, const char *v) {
    JS_SetPropertyStr(ctx, o, k, JS_NewString(ctx, v ? v : ""));
}
static void set_b(JSContext *ctx, JSValue o, const char *k, bool v) {
    JS_SetPropertyStr(ctx, o, k, JS_NewBool(ctx, v));
}

/* Installs fns as jw.<name>. */
static int attach(JSContext *ctx, const char *name, const JSCFunctionListEntry *fns, int n,
                  const JSCFunctionListEntry *sys_fns, int sys_n) {
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue jw = JS_GetPropertyStr(ctx, g, "jw");
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyFunctionList(ctx, o, fns, n);
    if (sys_fns && is_system()) JS_SetPropertyFunctionList(ctx, o, sys_fns, sys_n);
    JS_SetPropertyStr(ctx, jw, name, o);
    JS_FreeValue(ctx, jw);
    JS_FreeValue(ctx, g);
    return 0;
}

#define FN(name) static JSValue name(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
#define UNUSED (void)ctx; (void)this_val; (void)argc; (void)argv

/* ---------------------------------------------------------- jw.alarm */

static JSValue alarm_obj(JSContext *ctx, int id) {
    const werk_alarm_t *a = werk_alarm_get(id);
    if (!a) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    set_i(ctx, o, "id", id);
    set_i(ctx, o, "hour", a->hour);
    set_i(ctx, o, "minute", a->minute);
    set_i(ctx, o, "days", a->days);
    set_b(ctx, o, "enabled", a->enabled);
    set_s(ctx, o, "label", a->label);
    set_b(ctx, o, "snoozed", a->snooze_until != 0);
    int64_t next = werk_alarm_next(id, werk_port_now());
    JS_SetPropertyStr(ctx, o, "next", next ? JS_NewInt64(ctx, next) : JS_NULL);
    return o;
}

FN(alarm_list) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    uint32_t n = 0;
    for (int i = 0; i < WERK_ALARM_MAX; i++)
        if (werk_alarm_get(i)) JS_SetPropertyUint32(ctx, arr, n++, alarm_obj(ctx, i));
    return arr;
}

FN(alarm_get) { (void)this_val; return alarm_obj(ctx, argi(ctx, argc, argv, 0, -1)); }

/* add(hour, minute, days?, label?) -> id, or -1 if full/invalid */
FN(alarm_add) {
    (void)this_val;
    char label[WERK_ALARM_LABEL_MAX];
    args(ctx, argc, argv, 3, label, sizeof label);
    return JS_NewInt32(ctx, werk_alarm_add(argi(ctx, argc, argv, 0, -1), argi(ctx, argc, argv, 1, -1),
                                           (uint8_t)argi(ctx, argc, argv, 2, 0), label));
}

FN(alarm_update) {
    (void)this_val;
    char label[WERK_ALARM_LABEL_MAX];
    args(ctx, argc, argv, 4, label, sizeof label);
    return JS_NewBool(ctx, werk_alarm_update(argi(ctx, argc, argv, 0, -1), argi(ctx, argc, argv, 1, -1),
                                             argi(ctx, argc, argv, 2, -1),
                                             (uint8_t)argi(ctx, argc, argv, 3, 0), label));
}

FN(alarm_enable) {
    (void)this_val;
    bool on = argc < 2 || JS_ToBool(ctx, argv[1]);
    return JS_NewBool(ctx, werk_alarm_set_enabled(argi(ctx, argc, argv, 0, -1), on));
}

FN(alarm_remove) { (void)this_val; return JS_NewBool(ctx, werk_alarm_remove(argi(ctx, argc, argv, 0, -1))); }

FN(alarm_next) {
    UNUSED;
    int64_t at = 0;
    int id = werk_alarm_next_any(werk_port_now(), &at);
    if (id < 0) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    set_i(ctx, o, "id", id);
    set_i(ctx, o, "at", at);
    return o;
}

FN(alarm_snooze) {
    (void)this_val;
    return JS_NewBool(ctx, werk_alarm_snooze(argi(ctx, argc, argv, 0, -1), werk_port_now(),
                                             argi(ctx, argc, argv, 1, 0)));
}

FN(alarm_dismiss) { (void)this_val; return JS_NewBool(ctx, werk_alarm_dismiss(argi(ctx, argc, argv, 0, -1))); }

static const JSCFunctionListEntry ALARM_FNS[] = {
    JS_CFUNC_DEF("list", 0, alarm_list),     JS_CFUNC_DEF("get", 1, alarm_get),
    JS_CFUNC_DEF("add", 4, alarm_add),       JS_CFUNC_DEF("update", 5, alarm_update),
    JS_CFUNC_DEF("enable", 2, alarm_enable), JS_CFUNC_DEF("remove", 1, alarm_remove),
    JS_CFUNC_DEF("next", 0, alarm_next),     JS_CFUNC_DEF("snooze", 2, alarm_snooze),
    JS_CFUNC_DEF("dismiss", 1, alarm_dismiss),
    JS_PROP_INT32_DEF("MAX", WERK_ALARM_MAX, 0),
    JS_PROP_INT32_DEF("WEEKDAYS", WERK_DAYS_WEEKDAYS, 0),
    JS_PROP_INT32_DEF("WEEKEND", WERK_DAYS_WEEKEND, 0),
    JS_PROP_INT32_DEF("DAILY", WERK_DAYS_ALL, 0),
};

static int install_alarm(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "alarm", ALARM_FNS, sizeof ALARM_FNS / sizeof ALARM_FNS[0], NULL, 0);
}
const js_module_def_t jw_alarm_module = { .name = "jw_alarm", .install = install_alarm };

/* --------------------------------------------------------- jw.chrono */

FN(sw_start) { UNUSED; werk_sw_start(werk_port_now_ms()); return JS_UNDEFINED; }
FN(sw_stop)  { UNUSED; werk_sw_stop(werk_port_now_ms()); return JS_UNDEFINED; }
FN(sw_reset) { UNUSED; werk_sw_reset(); return JS_UNDEFINED; }
FN(sw_running) { UNUSED; return JS_NewBool(ctx, werk_sw_running()); }
FN(sw_elapsed) { UNUSED; return JS_NewInt64(ctx, (int64_t)werk_sw_elapsed(werk_port_now_ms())); }
FN(sw_lap) { UNUSED; return JS_NewInt32(ctx, werk_sw_lap(werk_port_now_ms())); }
FN(sw_laps) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    for (int i = 0; i < werk_sw_lap_count(); i++)
        JS_SetPropertyUint32(ctx, arr, (uint32_t)i, JS_NewInt64(ctx, (int64_t)werk_sw_lap_ms(i)));
    return arr;
}

static const char *state_name(werk_timer_state_t s) {
    switch (s) {
    case WERK_TIMER_RUNNING: return "running";
    case WERK_TIMER_PAUSED:  return "paused";
    case WERK_TIMER_DONE:    return "done";
    default:                 return "idle";
    }
}

/* timerStart(ms) -> id, -1 if no slot / invalid duration */
FN(tm_start) {
    (void)this_val;
    double ms = argd(ctx, argc, argv, 0, 0);
    if (ms <= 0) return JS_NewInt32(ctx, -1);
    return JS_NewInt32(ctx, werk_timer_start((uint64_t)ms, werk_port_now_ms()));
}
FN(tm_pause)  { (void)this_val; return JS_NewBool(ctx, werk_timer_pause(argi(ctx, argc, argv, 0, -1), werk_port_now_ms())); }
FN(tm_resume) { (void)this_val; return JS_NewBool(ctx, werk_timer_resume(argi(ctx, argc, argv, 0, -1), werk_port_now_ms())); }
FN(tm_cancel) { (void)this_val; return JS_NewBool(ctx, werk_timer_cancel(argi(ctx, argc, argv, 0, -1))); }
FN(tm_list) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    uint32_t n = 0;
    uint64_t now = werk_port_now_ms();
    for (int i = 0; i < WERK_TIMER_MAX; i++) {
        werk_timer_state_t st = werk_timer_state(i);
        if (st == WERK_TIMER_IDLE) continue;
        JSValue o = JS_NewObject(ctx);
        set_i(ctx, o, "id", i);
        set_s(ctx, o, "state", state_name(st));
        set_i(ctx, o, "remaining", (int64_t)werk_timer_remaining(i, now));
        set_i(ctx, o, "duration", (int64_t)werk_timer_duration(i));
        JS_SetPropertyUint32(ctx, arr, n++, o);
    }
    return arr;
}
FN(chrono_format) {
    (void)this_val;
    char buf[12];
    double ms = argd(ctx, argc, argv, 0, 0);
    werk_chrono_format(ms > 0 ? (uint64_t)ms : 0, buf);
    return JS_NewString(ctx, buf);
}

static const JSCFunctionListEntry CHRONO_FNS[] = {
    JS_CFUNC_DEF("swStart", 0, sw_start),     JS_CFUNC_DEF("swStop", 0, sw_stop),
    JS_CFUNC_DEF("swReset", 0, sw_reset),     JS_CFUNC_DEF("swRunning", 0, sw_running),
    JS_CFUNC_DEF("swElapsed", 0, sw_elapsed), JS_CFUNC_DEF("swLap", 0, sw_lap),
    JS_CFUNC_DEF("swLaps", 0, sw_laps),
    JS_CFUNC_DEF("timerStart", 1, tm_start),  JS_CFUNC_DEF("timerPause", 1, tm_pause),
    JS_CFUNC_DEF("timerResume", 1, tm_resume), JS_CFUNC_DEF("timerCancel", 1, tm_cancel),
    JS_CFUNC_DEF("timers", 0, tm_list),       JS_CFUNC_DEF("format", 1, chrono_format),
};

static int install_chrono(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "chrono", CHRONO_FNS, sizeof CHRONO_FNS / sizeof CHRONO_FNS[0], NULL, 0);
}
const js_module_def_t jw_chrono_module = { .name = "jw_chrono", .install = install_chrono };

/* --------------------------------------------------------- jw.notify */

static JSValue notif_obj(JSContext *ctx, const werk_notification_t *n) {
    JSValue o = JS_NewObject(ctx);
    set_i(ctx, o, "id", n->id);
    set_i(ctx, o, "ts", n->ts);
    set_b(ctx, o, "read", n->read);
    set_s(ctx, o, "app", n->app);
    set_s(ctx, o, "title", n->title);
    set_s(ctx, o, "body", n->body);
    return o;
}

/* post(title, body) -> id. The source is always this app's own id - an
 * app can't post in another app's (or a messenger's) name. */
FN(nt_post) {
    (void)this_val;
    char title[WERK_NOTIFY_TITLE_MAX], body[WERK_NOTIFY_BODY_MAX];
    args(ctx, argc, argv, 0, title, sizeof title);
    args(ctx, argc, argv, 1, body, sizeof body);
    return JS_NewUint32(ctx, werk_notify_post(werk_port_now(), s_app_id, title, body));
}
FN(nt_unread) { UNUSED; return JS_NewInt32(ctx, werk_notify_unread()); }
FN(nt_list) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    for (int i = 0; i < werk_notify_count(); i++)
        JS_SetPropertyUint32(ctx, arr, (uint32_t)i, notif_obj(ctx, werk_notify_at(i)));
    return arr;
}
FN(nt_read) {
    (void)this_val;
    uint32_t id = 0;
    if (argc > 0) JS_ToUint32(ctx, &id, argv[0]);
    return JS_NewBool(ctx, werk_notify_mark_read(id));
}
FN(nt_read_all) { UNUSED; werk_notify_mark_all_read(); return JS_UNDEFINED; }
FN(nt_dismiss) {
    (void)this_val;
    uint32_t id = 0;
    if (argc > 0) JS_ToUint32(ctx, &id, argv[0]);
    return JS_NewBool(ctx, werk_notify_dismiss(id));
}
FN(nt_clear) { UNUSED; werk_notify_clear(); return JS_UNDEFINED; }

static const JSCFunctionListEntry NOTIFY_FNS[] = {
    JS_CFUNC_DEF("post", 2, nt_post), JS_CFUNC_DEF("unread", 0, nt_unread),
};
static const JSCFunctionListEntry NOTIFY_SYS_FNS[] = {
    JS_CFUNC_DEF("list", 0, nt_list),       JS_CFUNC_DEF("markRead", 1, nt_read),
    JS_CFUNC_DEF("markAllRead", 0, nt_read_all), JS_CFUNC_DEF("dismiss", 1, nt_dismiss),
    JS_CFUNC_DEF("clear", 0, nt_clear),
};

static int install_notify(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "notify", NOTIFY_FNS, sizeof NOTIFY_FNS / sizeof NOTIFY_FNS[0],
                  NOTIFY_SYS_FNS, sizeof NOTIFY_SYS_FNS / sizeof NOTIFY_SYS_FNS[0]);
}
const js_module_def_t jw_notify_module = { .name = "jw_notify", .install = install_notify };

/* --------------------------------------------------------- jw.health */

FN(hl_today) {
    UNUSED;
    uint32_t s = werk_health_today();
    JSValue o = JS_NewObject(ctx);
    set_i(ctx, o, "steps", s);
    set_i(ctx, o, "goal", werk_settings()->step_goal);
    set_i(ctx, o, "distance", werk_health_distance_m(s));
    set_i(ctx, o, "kcal", werk_health_kcal(s));
    JSValue h = JS_NewArray(ctx);
    for (int i = 0; i < 24; i++) JS_SetPropertyUint32(ctx, h, (uint32_t)i, JS_NewInt64(ctx, werk_health_hour(i)));
    JS_SetPropertyStr(ctx, o, "hours", h);
    return o;
}
/* history() -> 7 entries, [0] = yesterday; steps null where no data. */
FN(hl_history) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    for (int b = 1; b <= WERK_HISTORY_DAYS; b++) {
        const werk_day_t *d = werk_health_day(b);
        JSValue o = JS_NewObject(ctx);
        set_i(ctx, o, "back", b);
        JS_SetPropertyStr(ctx, o, "steps", d ? JS_NewInt64(ctx, d->steps) : JS_NULL);
        JS_SetPropertyUint32(ctx, arr, (uint32_t)(b - 1), o);
    }
    return arr;
}
FN(hl_hr) {
    UNUSED;
    uint16_t bpm = werk_health_last_hr();
    if (!bpm) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    set_i(ctx, o, "bpm", bpm);
    set_i(ctx, o, "ts", werk_health_last_hr_ts());
    return o;
}

static const JSCFunctionListEntry HEALTH_FNS[] = {
    JS_CFUNC_DEF("today", 0, hl_today), JS_CFUNC_DEF("history", 0, hl_history),
    JS_CFUNC_DEF("heartRate", 0, hl_hr),
};

static int install_health(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "health", HEALTH_FNS, sizeof HEALTH_FNS / sizeof HEALTH_FNS[0], NULL, 0);
}
const js_module_def_t jw_health_module = { .name = "jw_health", .install = install_health };

/* ------------------------------------------------------- jw.settings */

FN(st_get) {
    (void)this_val;
    char key[32];
    args(ctx, argc, argv, 0, key, sizeof key);
    const werk_setting_desc_t *d = werk_settings_find(key);
    if (!d) return JS_UNDEFINED;
    if (d->type == WERK_SET_INT) { int32_t v = 0; werk_settings_get_int(key, &v); return JS_NewInt32(ctx, v); }
    const char *s = ""; werk_settings_get_str(key, &s);
    return JS_NewString(ctx, s);
}
FN(st_keys) {
    UNUSED;
    JSValue arr = JS_NewArray(ctx);
    for (int i = 0; i < werk_settings_count(); i++) {
        const werk_setting_desc_t *d = werk_settings_desc(i);
        JSValue o = JS_NewObject(ctx);
        set_s(ctx, o, "key", d->key);
        set_s(ctx, o, "type", d->type == WERK_SET_INT ? "int" : "string");
        if (d->type == WERK_SET_INT) { set_i(ctx, o, "min", d->min); set_i(ctx, o, "max", d->max); }
        JS_SetPropertyUint32(ctx, arr, (uint32_t)i, o);
    }
    return arr;
}
/* set(key, value) -> true, or false if unknown/out of range. */
FN(st_set) {
    (void)this_val;
    char key[32];
    args(ctx, argc, argv, 0, key, sizeof key);
    const werk_setting_desc_t *d = werk_settings_find(key);
    if (!d || argc < 2) return JS_FALSE;
    if (d->type == WERK_SET_INT) {
        if (!JS_IsNumber(argv[1]) && !JS_IsBool(argv[1])) return JS_FALSE;
        int32_t v = JS_IsBool(argv[1]) ? JS_ToBool(ctx, argv[1]) : argi(ctx, argc, argv, 1, 0);
        return JS_NewBool(ctx, werk_settings_set_int(key, v));
    }
    char val[WERK_ID_MAX];
    args(ctx, argc, argv, 1, val, sizeof val);
    return JS_NewBool(ctx, werk_settings_set_str(key, val));
}
FN(st_pin)   { (void)this_val; char id[WERK_ID_MAX]; args(ctx, argc, argv, 0, id, sizeof id); return JS_NewInt32(ctx, werk_settings_pin(id)); }
FN(st_unpin) { (void)this_val; char id[WERK_ID_MAX]; args(ctx, argc, argv, 0, id, sizeof id); return JS_NewBool(ctx, werk_settings_unpin(id)); }
FN(st_dnd)   { UNUSED; return JS_NewBool(ctx, werk_settings_dnd_active(werk_port_now())); }

static const JSCFunctionListEntry SETTINGS_FNS[] = {
    JS_CFUNC_DEF("get", 1, st_get), JS_CFUNC_DEF("keys", 0, st_keys),
    JS_CFUNC_DEF("dndActive", 0, st_dnd),
};
static const JSCFunctionListEntry SETTINGS_SYS_FNS[] = {
    JS_CFUNC_DEF("set", 2, st_set), JS_CFUNC_DEF("pin", 1, st_pin), JS_CFUNC_DEF("unpin", 1, st_unpin),
};

static int install_settings(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "settings", SETTINGS_FNS, sizeof SETTINGS_FNS / sizeof SETTINGS_FNS[0],
                  SETTINGS_SYS_FNS, sizeof SETTINGS_SYS_FNS / sizeof SETTINGS_SYS_FNS[0]);
}
const js_module_def_t jw_settings_module = { .name = "jw_settings", .install = install_settings };

/* -------------------------------------------------------- jw.weather */

FN(wx_current) {
    UNUSED;
    const werk_weather_t *w = werk_weather();
    if (!w->updated) return JS_NULL;
    JSValue o = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, o, "temp", JS_NewFloat64(ctx, w->temp_c10 / 10.0));
    JS_SetPropertyStr(ctx, o, "hi", JS_NewFloat64(ctx, w->hi_c10 / 10.0));
    JS_SetPropertyStr(ctx, o, "lo", JS_NewFloat64(ctx, w->lo_c10 / 10.0));
    set_i(ctx, o, "code", w->code);
    set_s(ctx, o, "text", werk_weather_describe(w->code));
    set_s(ctx, o, "icon", werk_weather_icon(w->code));
    set_i(ctx, o, "humidity", w->humidity);
    set_s(ctx, o, "city", w->city);
    set_i(ctx, o, "updated", w->updated);
    set_b(ctx, o, "stale", !werk_weather_valid(werk_port_now()));
    JSValue days = JS_NewArray(ctx);
    for (int i = 0; i < w->ndays; i++) {
        JSValue d = JS_NewObject(ctx);
        JS_SetPropertyStr(ctx, d, "hi", JS_NewFloat64(ctx, w->days[i].hi_c10 / 10.0));
        JS_SetPropertyStr(ctx, d, "lo", JS_NewFloat64(ctx, w->days[i].lo_c10 / 10.0));
        set_i(ctx, d, "code", w->days[i].code);
        set_s(ctx, d, "icon", werk_weather_icon(w->days[i].code));
        JS_SetPropertyUint32(ctx, days, (uint32_t)i, d);
    }
    JS_SetPropertyStr(ctx, o, "days", days);
    return o;
}

static const JSCFunctionListEntry WEATHER_FNS[] = { JS_CFUNC_DEF("current", 0, wx_current) };

static int install_weather(js_engine_t *e, void *c) {
    (void)e;
    return attach(c, "weather", WEATHER_FNS, 1, NULL, 0);
}
const js_module_def_t jw_weather_module = { .name = "jw_weather", .install = install_weather };

/* ----------------------------------------------------------- jw.i18n */

FN(i18n_lang) { UNUSED; return JS_NewString(ctx, werk_i18n_lang()); }
/* sys(key) - a system string (day names, common button labels) in the
 * device language, so apps don't each ship their own "Mon".."Sun". */
FN(i18n_sys) {
    (void)this_val;
    char key[48];
    args(ctx, argc, argv, 0, key, sizeof key);
    return JS_NewString(ctx, werk_i18n(key));
}
/* pick({en: {...}, de: {...}}) -> the table for the device language,
 * else "en", else undefined. An app's own strings stay in the app
 * (bundled in its bytecode), only the choice comes from Werk. */
FN(i18n_pick) {
    (void)this_val;
    if (argc < 1 || !JS_IsObject(argv[0])) return JS_UNDEFINED;
    JSValue v = JS_GetPropertyStr(ctx, argv[0], werk_i18n_lang());
    if (!JS_IsUndefined(v)) return v;
    return JS_GetPropertyStr(ctx, argv[0], "en");
}
FN(i18n_hour24) { UNUSED; return JS_NewBool(ctx, werk_settings()->hour24 != 0); }

/* jw.clock.now() - local wall-clock time as [y, mo, d, h, mi, s, wday]
 * (wday 0 = Monday, the openWatchOS time() shape) and jw.clock.ms() for
 * monotonic animation timing. Installed with jw.i18n, no permission:
 * reading the clock isn't sensitive. */
FN(clock_now) {
    UNUSED;
    werk_civil_t c;
    werk_civil(werk_port_now(), &c);
    JSValue a = JS_NewArray(ctx);
    int v[7] = { c.year, c.month, c.day, c.hour, c.minute, c.second, c.wday };
    for (uint32_t i = 0; i < 7; i++) JS_SetPropertyUint32(ctx, a, i, JS_NewInt32(ctx, v[i]));
    return a;
}
FN(clock_secs) { UNUSED; return JS_NewInt64(ctx, werk_port_now()); }
FN(clock_ms) { UNUSED; return JS_NewInt64(ctx, (int64_t)werk_port_now_ms()); }

static const JSCFunctionListEntry I18N_FNS[] = {
    JS_CFUNC_DEF("language", 0, i18n_lang), JS_CFUNC_DEF("sys", 1, i18n_sys),
    JS_CFUNC_DEF("pick", 1, i18n_pick),     JS_CFUNC_DEF("hour24", 0, i18n_hour24),
};
static const JSCFunctionListEntry CLOCK_FNS[] = {
    JS_CFUNC_DEF("now", 0, clock_now), JS_CFUNC_DEF("seconds", 0, clock_secs),
    JS_CFUNC_DEF("ms", 0, clock_ms),
};

static int install_i18n(js_engine_t *e, void *c) {
    (void)e;
    attach(c, "clock", CLOCK_FNS, sizeof CLOCK_FNS / sizeof CLOCK_FNS[0], NULL, 0);
    return attach(c, "i18n", I18N_FNS, sizeof I18N_FNS / sizeof I18N_FNS[0], NULL, 0);
}
const js_module_def_t jw_i18n_module = { .name = "jw_i18n", .install = install_i18n };
