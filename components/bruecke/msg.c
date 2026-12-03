#include <stdio.h>
#include <string.h>
#include "bruecke/msg.h"
#include "bruecke/kjson.h"
#include "werk/werk.h"
#include "werk/settings.h"
#include "werk/notify.h"
#include "werk/weather.h"
#include "werk/health.h"

static struct { char fw[24], board[32], name[32]; } ID = { "?", "?", "KaliberOS" };

/* remote notification id -> Werk id, newest wins when full */
#define MAP_N 16
static struct { char rid[32]; uint32_t wid; } MAP[MAP_N];
static int map_next;

void br_msg_set_identity(const char *fw, const char *board, const char *name) {
    snprintf(ID.fw, sizeof ID.fw, "%s", fw ? fw : "?");
    snprintf(ID.board, sizeof ID.board, "%s", board ? board : "?");
    snprintf(ID.name, sizeof ID.name, "%s", name ? name : "KaliberOS");
}

void br_msg_reset(void) { memset(MAP, 0, sizeof MAP); map_next = 0; }

const char *br_msg_remote_note(uint32_t wid) {
    for (int i = 0; i < MAP_N; i++) if (MAP[i].wid == wid && MAP[i].rid[0]) return MAP[i].rid;
    return NULL;
}

static int16_t c10(double v) { double x = v * 10.0; return (int16_t)(x < 0 ? x - 0.5 : x + 0.5); }

static bool is(const char *ch, size_t chl, const char *name) { return strlen(name) == chl && !memcmp(ch, name, chl); }

static size_t hello_reply(char *r, size_t cap) {
    int n = snprintf(r, cap, "hello {\"proto\":%d,\"fw\":\"%s\",\"board\":\"%s\",\"name\":\"%s\","
                     "\"caps\":[\"time\",\"notify\",\"weather\",\"settings\",\"music\",\"find\","
                     "\"app\",\"install\",\"ota\",\"health\"]}", BR_PROTO, ID.fw, ID.board, ID.name);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static bool apply_weather(const char *p, size_t n, int64_t now) {
    werk_weather_t w = { 0 };
    double t, v;
    if (!kj_num(p, n, "t", &t) || !kj_num(p, n, "code", &v)) return false;
    w.temp_c10 = c10(t);
    w.code = (int16_t)v;
    if (kj_num(p, n, "hi", &v)) w.hi_c10 = c10(v);
    if (kj_num(p, n, "lo", &v)) w.lo_c10 = c10(v);
    if (kj_num(p, n, "hum", &v) && v >= 0 && v <= 100) w.humidity = (uint8_t)v;
    kj_str(p, n, "city", w.city, sizeof w.city);
    w.updated = now;
    const char *arr; size_t al;
    if (kj_raw(p, n, "days", &arr, &al)) {
        size_t pos = 0; const char *el; size_t el_n;
        while (w.ndays < WERK_WEATHER_DAYS && kj_array_next(arr, al, &pos, &el, &el_n)) {
            size_t p2 = 0; const char *x; size_t xl; double d[3]; int k = 0;
            while (k < 3 && kj_array_next(el, el_n, &p2, &x, &xl)) {
                char b[24]; if (xl >= sizeof b) break;
                memcpy(b, x, xl); b[xl] = 0;
                if (sscanf(b, "%lf", &d[k]) != 1) break;
                k++;
            }
            if (k != 3) break;
            w.days[w.ndays].hi_c10 = c10(d[0]);
            w.days[w.ndays].lo_c10 = c10(d[1]);
            w.days[w.ndays].code = (int16_t)d[2];
            w.ndays++;
        }
    }
    werk_weather_set(&w);
    return true;
}

static bool apply_notify(const char *p, size_t n, int64_t now) {
    char rid[32] = "", app[WERK_NOTIFY_APP_MAX], title[WERK_NOTIFY_TITLE_MAX], body[WERK_NOTIFY_BODY_MAX];
    if (!kj_str(p, n, "app", app, sizeof app)) return false;
    if (!kj_str(p, n, "title", title, sizeof title)) title[0] = 0;
    if (!kj_str(p, n, "body", body, sizeof body)) body[0] = 0;
    kj_str(p, n, "id", rid, sizeof rid);
    /* same phone id again = the phone updated it: replace, don't stack */
    for (int i = 0; rid[0] && i < MAP_N; i++)
        if (!strcmp(MAP[i].rid, rid)) { werk_notify_dismiss(MAP[i].wid); MAP[i].rid[0] = 0; }
    uint32_t wid = werk_notify_post(now, app, title, body);
    if (rid[0]) {
        snprintf(MAP[map_next].rid, sizeof MAP[map_next].rid, "%s", rid);
        MAP[map_next].wid = wid;
        map_next = (map_next + 1) % MAP_N;
    }
    return true;
}

static bool apply_clear(const char *p, size_t n) {
    char rid[32];
    bool all;
    if (kj_bool(p, n, "all", &all) && all) { werk_notify_clear(); br_msg_reset(); return true; }
    if (!kj_str(p, n, "id", rid, sizeof rid)) return false;
    for (int i = 0; i < MAP_N; i++)
        if (MAP[i].rid[0] && !strcmp(MAP[i].rid, rid)) { werk_notify_dismiss(MAP[i].wid); MAP[i].rid[0] = 0; return true; }
    return false;
}

static bool apply_setting(const char *p, size_t n) {
    char key[32], sv[WERK_ID_MAX];
    double v;
    if (!kj_str(p, n, "key", key, sizeof key)) return false;
    const werk_setting_desc_t *d = werk_settings_find(key);
    if (!d) return false;
    if (d->type == WERK_SET_INT) {
        bool b;
        if (kj_num(p, n, "value", &v)) return werk_settings_set_int(key, (int32_t)v);
        if (kj_bool(p, n, "value", &b)) return werk_settings_set_int(key, b);
        return false;
    }
    return kj_str(p, n, "value", sv, sizeof sv) && werk_settings_set_str(key, sv);
}

size_t br_msg_apply(const char *msg, size_t len, int64_t now, br_action_t *act, char *reply, size_t cap) {
    memset(act, 0, sizeof *act);
    const char *sp = memchr(msg, ' ', len);
    size_t chl = sp ? (size_t)(sp - msg) : len;
    const char *p = sp ? sp + 1 : msg + len;
    size_t pl = sp ? len - chl - 1 : 0;
    act->text = p; act->text_len = pl;

    if (is(msg, chl, "hello")) return hello_reply(reply, cap);
    if (is(msg, chl, "time")) {
        double utc, off;
        if (!kj_num(p, pl, "utc", &utc) || utc < 1.6e9) return 0;
        if (kj_num(p, pl, "offset", &off)) werk_settings_set_int("utc_offset", (int32_t)off);
        act->type = BR_ACT_SET_TIME;
        act->utc = (int64_t)utc;
        return 0;
    }
    if (is(msg, chl, "notify")) { if (apply_notify(p, pl, now)) act->type = BR_ACT_UPDATED; return 0; }
    if (is(msg, chl, "notify.clear")) { if (apply_clear(p, pl)) act->type = BR_ACT_UPDATED; return 0; }
    if (is(msg, chl, "weather")) { if (apply_weather(p, pl, now)) act->type = BR_ACT_UPDATED; return 0; }
    if (is(msg, chl, "settings")) { if (apply_setting(p, pl)) act->type = BR_ACT_UPDATED; return 0; }
    if (is(msg, chl, "music")) { act->type = BR_ACT_MUSIC; return 0; }
    if (is(msg, chl, "find")) { act->type = BR_ACT_FIND; return 0; }
    if (is(msg, chl, "store")) { act->type = BR_ACT_STORE; return 0; }
    if (is(msg, chl, "install") || is(msg, chl, "ota")) {
        double size, crc;
        if (!kj_num(p, pl, "size", &size) || !kj_num(p, pl, "crc", &crc) || size <= 0) return 0;
        act->type = is(msg, chl, "ota") ? BR_ACT_OTA : BR_ACT_INSTALL;
        act->size = (uint32_t)size;
        act->crc = (uint32_t)crc;
        kj_str(p, pl, "name", act->id, sizeof act->id);
        return 0;
    }
    if (chl > 4 && !memcmp(msg, "app:", 4) && chl - 4 < sizeof act->id) {
        memcpy(act->id, msg + 4, chl - 4);
        act->id[chl - 4] = 0;
        act->type = BR_ACT_APP;
        return 0;
    }
    return 0;   /* unknown channel: ignored (§5) */
}

size_t br_msg_health(char *out, size_t cap, int64_t now) {
    werk_civil_t c;
    werk_civil(now, &c);
    uint32_t s = werk_health_today();
    int n = snprintf(out, cap, "health {\"day\":\"%04d-%02d-%02d\",\"steps\":%lu,\"kcal\":%lu,\"m\":%lu,\"hr\":%u}",
                     c.year, c.month, c.day, (unsigned long)s, (unsigned long)werk_health_kcal(s),
                     (unsigned long)werk_health_distance_m(s), werk_health_last_hr());
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}
