/* Host tests for components/werk - plain gcc, no ESP-IDF.
 * Run: tests/host/run.sh */
#include <stdio.h>
#include <string.h>
#include "werk/werk.h"
#include "werk/settings.h"
#include "werk/alarm.h"
#include "werk/chrono.h"
#include "werk/notify.h"
#include "werk/health.h"
#include "werk/weather.h"
#include "werk/i18n.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); checks++; \
    if (_a != _b) { fails++; printf("FAIL %s:%d: %s == %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
#define STREQ(a, b) do { checks++; if (strcmp((a), (b)) != 0) { fails++; \
    printf("FAIL %s:%d: %s == \"%s\", want \"%s\"\n", __FILE__, __LINE__, #a, (a), (b)); } } while (0)

/* 2026-12-03 is a Thursday. */
#define T(y, mo, d, h, mi, s) werk_from_civil(y, mo, d, h, mi, s)

static void test_civil(void) {
    werk_civil_t c;
    werk_civil(0, &c);
    EQ(c.year, 1970); EQ(c.month, 1); EQ(c.day, 1); EQ(c.wday, 3);
    werk_civil(T(2026, 12, 3, 9, 42, 7), &c);
    EQ(c.year, 2026); EQ(c.month, 12); EQ(c.day, 3);
    EQ(c.hour, 9); EQ(c.minute, 42); EQ(c.second, 7); EQ(c.wday, 3);
    werk_civil(T(2024, 2, 29, 23, 59, 59), &c);           /* leap day */
    EQ(c.month, 2); EQ(c.day, 29); EQ(c.wday, 3);
    werk_civil(T(2000, 3, 1, 0, 0, 0), &c);
    EQ(c.month, 3); EQ(c.day, 1); EQ(c.wday, 2);
    werk_civil(-1, &c);                                    /* 1969-12-31 23:59:59 */
    EQ(c.year, 1969); EQ(c.day, 31); EQ(c.hour, 23); EQ(c.wday, 2);
    /* round trip over a few years, every 7 hours */
    int bad = 0;
    for (int64_t t = T(2025, 1, 1, 0, 0, 0); t < T(2029, 1, 1, 0, 0, 0); t += 7 * 3600 + 13) {
        werk_civil(t, &c);
        if (werk_from_civil(c.year, c.month, c.day, c.hour, c.minute, c.second) != t) bad++;
    }
    EQ(bad, 0);
}

static void test_settings(void) {
    werk_reset_all();
    const werk_settings_t *s = werk_settings();
    EQ(s->brightness, 80);
    STREQ(s->language, "en");
    CHECK(werk_settings_set_int("brightness", 40));
    EQ(s->brightness, 40);
    CHECK(werk_dirty_mask() & (1u << WERK_SVC_SETTINGS));
    CHECK(!werk_settings_set_int("brightness", 101));
    CHECK(!werk_settings_set_int("brightness", 2));
    CHECK(!werk_settings_set_int("nope", 1));
    CHECK(!werk_settings_set_int("language", 1));          /* wrong type */
    CHECK(werk_settings_set_str("language", "de"));
    CHECK(!werk_settings_set_str("language", "toolong-x"));
    CHECK(!werk_settings_set_str("language", "d e"));
    int32_t v = 0;
    CHECK(werk_settings_get_int("step_goal", &v)); EQ(v, 8000);
    const char *str;
    CHECK(werk_settings_get_str("language", &str)); STREQ(str, "de");

    /* pins */
    EQ(werk_settings_pin("a.b.c"), 0);
    EQ(werk_settings_pin("a.b.c"), 0);                     /* idempotent */
    EQ(werk_settings_pin("x.y.z"), 1);
    EQ(werk_settings_pin("q.q.q"), 2);
    EQ(werk_settings_pin("full.full"), -1);
    CHECK(werk_settings_unpin("x.y.z"));
    EQ(werk_settings_pin("full.full"), 1);

    /* dnd window across midnight */
    werk_settings_set_int("dnd_sched", 1);
    CHECK(werk_settings_dnd_active(T(2026, 12, 3, 23, 30, 0)));
    CHECK(werk_settings_dnd_active(T(2026, 12, 3, 6, 59, 0)));
    CHECK(!werk_settings_dnd_active(T(2026, 12, 3, 7, 0, 0)));
    CHECK(!werk_settings_dnd_active(T(2026, 12, 3, 12, 0, 0)));
    werk_settings_set_int("dnd", 1);
    CHECK(werk_settings_dnd_active(T(2026, 12, 3, 12, 0, 0)));

    /* persistence round trip + corrupted blob rejected */
    uint8_t buf[1024];
    size_t n = werk_settings_save(buf, sizeof buf);
    CHECK(n > 0);
    werk_settings_reset();
    EQ(werk_settings()->brightness, 80);
    CHECK(werk_settings_load(buf, n));
    EQ(werk_settings()->brightness, 40);
    STREQ(werk_settings()->language, "de");
    STREQ(werk_settings()->pins[1], "full.full");
    CHECK(!werk_settings_load(buf, n - 1));
    buf[4] ^= 1;                                           /* version */
    CHECK(!werk_settings_load(buf, n));
    buf[4] ^= 1;
    /* out-of-range field inside an otherwise valid blob resets to default */
    werk_settings_t raw;
    memcpy(&raw, buf + 10, sizeof raw);
    raw.brightness = 5000;
    memcpy(buf + 10, &raw, sizeof raw);
    CHECK(werk_settings_load(buf, n));
    EQ(werk_settings()->brightness, 80);
    CHECK(werk_settings_count() >= 19);
}

static void test_alarm(void) {
    werk_reset_all();
    int64_t now = T(2026, 12, 3, 6, 58, 30);               /* Thursday */
    int a = werk_alarm_add(7, 0, WERK_DAYS_WEEKDAYS, "Work");
    int b = werk_alarm_add(9, 30, 0, "Once");
    EQ(a, 0); EQ(b, 1);
    EQ(werk_alarm_add(24, 0, 0, NULL), -1);
    EQ(werk_alarm_next(a, now), T(2026, 12, 3, 7, 0, 0));
    int64_t at;
    EQ(werk_alarm_next_any(now, &at), a);
    EQ(at, T(2026, 12, 3, 7, 0, 0));

    EQ(werk_alarm_tick(now), -1);
    EQ(werk_alarm_tick(T(2026, 12, 3, 6, 59, 59)), -1);
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 0, 0)), a);
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 0, 20)), -1);     /* once per minute */
    /* next weekday after Thursday 07:00 is Friday */
    EQ(werk_alarm_next(a, T(2026, 12, 3, 7, 0, 0)), T(2026, 12, 4, 7, 0, 0));
    /* Friday -> Monday (weekend skipped) */
    EQ(werk_alarm_next(a, T(2026, 12, 4, 7, 0, 0)), T(2026, 12, 7, 7, 0, 0));

    /* snooze */
    CHECK(werk_alarm_snooze(a, T(2026, 12, 3, 7, 0, 10), 5));
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 4, 59)), -1);
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 5, 0)), a);
    EQ(werk_alarm_get(a)->snooze_until, 0);
    CHECK(werk_alarm_get(a)->enabled);

    /* one-shot disables itself */
    EQ(werk_alarm_tick(T(2026, 12, 3, 9, 30, 5)), b);
    CHECK(!werk_alarm_get(b)->enabled);
    EQ(werk_alarm_next(b, T(2026, 12, 3, 9, 31, 0)), 0);

    /* catch-up of a few missed minutes, but not hours */
    werk_alarm_reset();
    int c = werk_alarm_add(8, 0, WERK_DAYS_ALL, "");
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 59, 0)), -1);
    EQ(werk_alarm_tick(T(2026, 12, 3, 8, 3, 0)), c);       /* woke 3 min late */
    werk_alarm_reset();
    c = werk_alarm_add(8, 0, WERK_DAYS_ALL, "");
    EQ(werk_alarm_tick(T(2026, 12, 3, 7, 59, 0)), -1);
    EQ(werk_alarm_tick(T(2026, 12, 3, 11, 0, 0)), -1);     /* 3 h late: dropped */

    /* two alarms in the same minute both ring, on successive calls */
    werk_alarm_reset();
    int d = werk_alarm_add(10, 0, 0, "x");
    int e = werk_alarm_add(10, 0, 0, "y");
    EQ(werk_alarm_tick(T(2026, 12, 3, 9, 59, 0)), -1);
    int64_t t10 = T(2026, 12, 3, 10, 0, 1);
    EQ(werk_alarm_tick(t10), d);
    EQ(werk_alarm_tick(t10), e);
    EQ(werk_alarm_tick(t10), -1);

    /* label truncation keeps UTF-8 whole: 22 x 'a' + "ü" (2 bytes) = 24 > 23 */
    werk_alarm_reset();
    int f = werk_alarm_add(1, 1, 0, "aaaaaaaaaaaaaaaaaaaaaa\xc3\xbc");
    EQ(strlen(werk_alarm_get(f)->label), 22);

    /* persistence */
    uint8_t buf[1024];
    size_t n = werk_alarm_save(buf, sizeof buf);
    werk_alarm_reset();
    EQ(werk_alarm_count(), 0);
    CHECK(werk_alarm_load(buf, n));
    EQ(werk_alarm_count(), 1);
    CHECK(werk_alarm_remove(f));
    CHECK(!werk_alarm_remove(f));
}

static void test_chrono(void) {
    werk_reset_all();
    werk_sw_start(1000);
    EQ(werk_sw_elapsed(1500), 500);
    EQ(werk_sw_lap(1500), 1);
    EQ(werk_sw_lap(2700), 2);
    EQ(werk_sw_lap_ms(0), 500);
    EQ(werk_sw_lap_ms(1), 1200);
    werk_sw_stop(3000);
    EQ(werk_sw_elapsed(9999), 2000);
    EQ(werk_sw_lap(5000), -1);                             /* not running */
    werk_sw_start(10000);
    EQ(werk_sw_elapsed(10500), 2500);
    werk_sw_reset();
    EQ(werk_sw_elapsed(20000), 0);

    int t = werk_timer_start(60000, 0);
    EQ(t, 0);
    EQ(werk_timer_remaining(t, 10000), 50000);
    CHECK(werk_timer_pause(t, 10000));
    EQ(werk_timer_remaining(t, 99999), 50000);
    CHECK(werk_timer_resume(t, 100000));
    EQ(werk_timer_tick(149999), -1);
    EQ(werk_timer_tick(150000), t);
    EQ(werk_timer_tick(150001), -1);                       /* reported once */
    EQ(werk_timer_state(t), WERK_TIMER_DONE);
    EQ(werk_timer_start(0, 0), -1);
    for (int i = 0; i < WERK_TIMER_MAX - 1; i++) CHECK(werk_timer_start(1000, 0) >= 0);
    EQ(werk_timer_start(1000, 0), t);                      /* reuses the seen DONE slot */
    EQ(werk_timer_start(1000, 0), -1);

    char s[12];
    werk_chrono_format(61230, s);   STREQ(s, "01:01.23");
    werk_chrono_format(3723000, s); STREQ(s, "1:02:03");
}

static void test_notify(void) {
    werk_reset_all();
    EQ(werk_notify_count(), 0);
    uint32_t first = werk_notify_post(100, "Signal", "Anna", "Hi!");
    for (int i = 0; i < WERK_NOTIFY_MAX + 3; i++) werk_notify_post(200 + i, "Mail", "Subject", "Body");
    EQ(werk_notify_count(), WERK_NOTIFY_MAX);
    CHECK(werk_notify_find(first) == NULL);                /* oldest dropped */
    EQ(werk_notify_unread(), WERK_NOTIFY_MAX);
    const werk_notification_t *n0 = werk_notify_at(0);
    EQ(n0->ts, 200 + WERK_NOTIFY_MAX + 2);
    uint32_t mid = werk_notify_at(5)->id;
    uint32_t after = werk_notify_at(6)->id;
    CHECK(werk_notify_mark_read(mid));
    EQ(werk_notify_unread(), WERK_NOTIFY_MAX - 1);
    CHECK(werk_notify_dismiss(mid));
    EQ(werk_notify_count(), WERK_NOTIFY_MAX - 1);
    EQ(werk_notify_at(5)->id, after);                      /* gap closed */
    EQ(werk_notify_at(0)->ts, 200 + WERK_NOTIFY_MAX + 2);  /* newest untouched */
    uint32_t x = werk_notify_post(999, "A", "B", "C");
    EQ(werk_notify_at(0)->id, x);
    EQ(werk_notify_count(), WERK_NOTIFY_MAX);
    /* control chars sanitized */
    werk_notify_post(1000, "x", "t\x01t", "line1\nline2");
    STREQ(werk_notify_at(0)->title, "t t");
    STREQ(werk_notify_at(0)->body, "line1\nline2");

    uint8_t buf[8192];
    size_t n = werk_notify_save(buf, sizeof buf);
    CHECK(n > 0);
    uint32_t newest = werk_notify_at(0)->id;
    werk_notify_clear();
    EQ(werk_notify_count(), 0);
    CHECK(werk_notify_load(buf, n));
    EQ(werk_notify_at(0)->id, newest);
    werk_notify_mark_all_read();
    EQ(werk_notify_unread(), 0);
}

static void test_health(void) {
    werk_reset_all();
    int64_t d1 = T(2026, 12, 2, 8, 0, 0);
    CHECK(werk_health_steps(d1, 100));                     /* first reading counts */
    EQ(werk_health_today(), 100);
    werk_health_steps(d1 + 3600, 600);
    EQ(werk_health_today(), 600);
    EQ(werk_health_hour(8), 100);
    EQ(werk_health_hour(9), 500);
    werk_health_steps(d1 + 3700, 50);                      /* sensor reset */
    EQ(werk_health_today(), 650);
    werk_health_steps(d1 + 3800, 50 + 999999);             /* garbage jump ignored */
    EQ(werk_health_today(), 650);
    werk_health_heart_rate(d1, 72);
    werk_health_heart_rate(d1, 300);                       /* rejected */
    EQ(werk_health_last_hr(), 72);
    EQ(werk_health_tick(d1 + 4000), WERK_EV_NONE);

    werk_settings_set_int("step_goal", 1000);
    werk_health_add_steps(d1 + 5000, 400);
    EQ(werk_health_tick(d1 + 5000), WERK_EV_GOAL_REACHED);
    EQ(werk_health_tick(d1 + 5001), WERK_EV_NONE);

    /* midnight rollover */
    int64_t d2 = T(2026, 12, 3, 0, 0, 5);
    EQ(werk_health_tick(d2), WERK_EV_DAY_ROLLOVER);
    EQ(werk_health_today(), 0);
    const werk_day_t *y = werk_health_day(1);
    CHECK(y != NULL);
    if (y) { EQ(y->steps, 1050); EQ(y->hr_min, 72); }
    CHECK(werk_health_day(2) == NULL);
    /* The ignored garbage reading still became the new baseline, so the
     * next (smaller) raw value reads as a sensor reset and counts whole. */
    werk_health_steps(d2 + 60, 2009);
    EQ(werk_health_today(), 2009);

    werk_event_t ev[8];
    werk_health_reset();
    werk_health_steps(T(2026, 12, 1, 12, 0, 0), 10);
    int n = werk_tick(T(2026, 12, 3, 12, 0, 0), 0, ev, 8); /* slept two days */
    EQ(n, 1);
    EQ(ev[0].type, WERK_EV_DAY_ROLLOVER);
    CHECK(werk_health_day(2) != NULL);                     /* Dec 1 is "back 2" */
    CHECK(werk_health_day(1) == NULL);                     /* no data on Dec 2 */

    EQ(werk_health_distance_m(1000), 750);
    EQ(werk_health_kcal(1000), 40);

    uint8_t buf[1024];
    size_t sz = werk_health_save(buf, sizeof buf);
    werk_health_reset();
    CHECK(werk_health_load(buf, sz));
    CHECK(werk_health_day(2) != NULL);
}

static void test_weather(void) {
    werk_reset_all();
    CHECK(!werk_weather_valid(1000));
    werk_weather_t w = { .temp_c10 = 45, .code = 61, .updated = 1000, .ndays = 9 };
    strcpy(w.city, "Hamburg");
    werk_weather_set(&w);
    EQ(werk_weather()->ndays, WERK_WEATHER_DAYS);
    CHECK(werk_weather_valid(1000 + 3600));
    CHECK(!werk_weather_valid(1000 + WERK_WEATHER_STALE_S + 1));
    STREQ(werk_weather_describe(61), "Rain");
    STREQ(werk_weather_icon(0), "sun");
    STREQ(werk_weather_icon(95), "storm");
    STREQ(werk_weather_icon(12345), "none");
    uint8_t buf[512];
    size_t n = werk_weather_save(buf, sizeof buf);
    werk_weather_reset();
    CHECK(werk_weather_load(buf, n));
    STREQ(werk_weather()->city, "Hamburg");
}

static void test_i18n(void) {
    werk_reset_all();
    STREQ(werk_i18n("app.alarms"), "Alarms");
    werk_settings_set_str("language", "de");
    STREQ(werk_i18n("app.alarms"), "Wecker");
    STREQ(werk_i18n("no.such.key"), "no.such.key");
    werk_settings_set_str("language", "fr");
    STREQ(werk_i18n("app.alarms"), "Alarms");              /* falls back to en */
    const char pack[] = "# French\napp.alarms\tReveils\r\nday.0\tlun\n\n";
    CHECK(werk_i18n_load_pack("fr", pack, sizeof pack - 1));
    STREQ(werk_i18n("app.alarms"), "Reveils");
    STREQ(werk_i18n("day.0"), "lun");
    STREQ(werk_i18n("app.timer"), "Timer");                /* key-level fallback */
    CHECK(!werk_i18n_load_pack("fr", "broken line\n", 12));
    STREQ(werk_i18n("app.alarms"), "Reveils");             /* old pack kept */
    werk_settings_set_str("language", "de");
    STREQ(werk_i18n("app.alarms"), "Wecker");              /* pack is for fr only */

    /* every built-in de key exists in en (fallback completeness) */
    werk_i18n_unload_pack();
    EQ(werk_i18n_builtin_count(), 2);
}

static void test_tick(void) {
    werk_reset_all();
    werk_alarm_add(7, 0, WERK_DAYS_ALL, "");
    int t = werk_timer_start(5000, 0);
    werk_event_t ev[8];
    EQ(werk_tick(T(2026, 12, 3, 6, 59, 0), 1000, ev, 8), 0);
    int n = werk_tick(T(2026, 12, 3, 7, 0, 0), 6000, ev, 8);
    EQ(n, 2);
    EQ(ev[0].type, WERK_EV_ALARM);
    EQ(ev[1].type, WERK_EV_TIMER_DONE);
    EQ(ev[1].id, t);
    STREQ(werk_event_name(ev[0].type), "alarm");
}

int main(void) {
    test_civil();
    test_settings();
    test_alarm();
    test_chrono();
    test_notify();
    test_health();
    test_weather();
    test_i18n();
    test_tick();
    printf("werk: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
