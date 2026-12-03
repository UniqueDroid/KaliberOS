/* Host tests for components/bruecke (frames, kjson, messages -> Werk). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bruecke/proto.h"
#include "bruecke/kjson.h"
#include "bruecke/msg.h"
#include "bruecke/crc32.h"
#include "werk/werk.h"
#include "werk/settings.h"
#include "werk/notify.h"
#include "werk/weather.h"

static int fails, checks;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); checks++; \
    if (_a != _b) { fails++; printf("FAIL %s:%d: %s == %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)
#define STREQ(a, b) do { checks++; if (strcmp((a), (b))) { fails++; printf("FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (a), (b)); } } while (0)

/* --------------------------------------------------- frame plumbing */
static uint8_t frames[64][256]; static size_t flen[64]; static int nframes;
static void emit(void *u, const uint8_t *f, size_t n) { (void)u; memcpy(frames[nframes], f, n); flen[nframes++] = n; }

static char got[BR_MSG_MAX + 1]; static int ngot;
static uint8_t bulk[8192]; static size_t nbulk; static int bulk_ok = -1;
static uint8_t acks[64][BR_HDR]; static int nacks;
static void on_msg(void *u, const char *m, size_t n) { (void)u; memcpy(got, m, n + 1); ngot++; }
static bool on_bulk(void *u, const uint8_t *d, size_t n) { (void)u; memcpy(bulk + nbulk, d, n); nbulk += n; return true; }
static void on_bulk_end(void *u, bool ok) { (void)u; bulk_ok = ok; }
static void on_send(void *u, const uint8_t *f, size_t n) { (void)u; if (n == BR_HDR) memcpy(acks[nacks++], f, BR_HDR); }
static const br_rx_cb_t CB = { on_msg, on_bulk, on_bulk_end, on_send };

static void bulk_send(br_rx_t *rx, uint16_t seq, const uint8_t *d, size_t n, size_t chunk, int skip) {
    int frag = 0;
    for (size_t off = 0; off < n; off += chunk, frag++) {
        uint8_t f[BR_HDR + 256];
        size_t k = n - off < chunk ? n - off : chunk;
        uint8_t fl = BR_F_BULK | (off == 0 ? BR_F_FIRST : 0) | (off + k >= n ? BR_F_LAST : 0)
                   | ((frag + 1) % BR_ACK_EVERY == 0 ? BR_F_ACK_REQ : 0);
        f[0] = BR_VERSION; f[1] = fl; f[2] = (uint8_t)seq; f[3] = (uint8_t)(seq >> 8);
        f[4] = (uint8_t)frag; f[5] = (uint8_t)(frag >> 8);
        memcpy(f + BR_HDR, d + off, k);
        if (frag == skip) continue;   /* lost on air */
        br_rx_frame(rx, f, BR_HDR + k);
    }
}

static void test_frames(void) {
    br_rx_t *rx = malloc(sizeof *rx);
    br_rx_init(rx, &CB, NULL);
    /* a message over several frames, MTU 23 (BLE default) */
    char msg[300];
    for (int i = 0; i < 299; i++) msg[i] = (char)('a' + i % 26);
    msg[299] = 0;
    nframes = 0;
    int n = br_tx_message(7, msg, 299, 23, emit, NULL);
    EQ(n, (299 + 16) / 17);
    for (int i = 0; i < nframes; i++) br_rx_frame(rx, frames[i], flen[i]);
    EQ(ngot, 1); STREQ(got, msg);
    /* lost middle frame: the whole message is dropped, nothing half */
    nframes = 0; ngot = 0;
    br_tx_message(8, msg, 299, 23, emit, NULL);
    for (int i = 0; i < nframes; i++) if (i != 3) br_rx_frame(rx, frames[i], flen[i]);
    EQ(ngot, 0);
    /* and the next message still works */
    nframes = 0;
    br_tx_message(9, "time {}", 7, 247, emit, NULL);
    EQ(nframes, 1);
    br_rx_frame(rx, frames[0], flen[0]);
    EQ(ngot, 1); STREQ(got, "time {}");
    /* wrong version / short frames are ignored */
    uint8_t bad[3] = { 9, 3, 0 };
    br_rx_frame(rx, bad, 3);
    EQ(ngot, 1);
    EQ(br_tx_message(1, msg, 10, BR_HDR, emit, NULL), 0);

    /* bulk: 5000 bytes in 200-byte fragments, acks every 16th + last */
    static uint8_t data[5000];
    for (int i = 0; i < 5000; i++) data[i] = (uint8_t)(i * 7);
    nbulk = 0; bulk_ok = -1; nacks = 0;
    bulk_send(rx, 20, data, sizeof data, 200, -1);
    EQ(bulk_ok, 1); EQ(nbulk, 5000); CHECK(!memcmp(bulk, data, 5000));
    EQ(nacks, 2);                          /* frag 15 and the last (24) */
    EQ(acks[1][4], 24);
    /* a lost fragment: the receiver acks the last good one and stops */
    nbulk = 0; bulk_ok = -1; nacks = 0;
    bulk_send(rx, 21, data, sizeof data, 200, 5);
    EQ(nbulk, 5 * 200); EQ(bulk_ok, -1);
    CHECK(nacks > 0); EQ(acks[0][4], 4);   /* "I have up to 4" */
    free(rx);

    EQ(br_crc32(0, (const uint8_t *)"123456789", 9), 0xCBF43926u);
}

static void test_kjson(void) {
    const char *j = "{ \"a\": 1.5, \"s\": \"Gr\\u00fc\\u00dfe \\\"x\\\"\", \"b\": true, \"n\": {\"x\":[1,2]}, \"d\": [[7,1,61],[5,-2,3]] }";
    size_t n = strlen(j);
    double v; bool b; char s[32];
    CHECK(kj_num(j, n, "a", &v)); CHECK(v == 1.5);
    CHECK(kj_bool(j, n, "b", &b)); CHECK(b);
    CHECK(kj_str(j, n, "s", s, sizeof s)); STREQ(s, "Grüße \"x\"");
    CHECK(!kj_num(j, n, "missing", &v));
    CHECK(!kj_num(j, n, "s", &v));
    const char *a; size_t al, pos = 0; const char *el; size_t ell; int k = 0;
    CHECK(kj_raw(j, n, "d", &a, &al));
    while (kj_array_next(a, al, &pos, &el, &ell)) k++;
    EQ(k, 2);
    char small[4];   /* "Gr" + 2-byte ü would need 5 */
    CHECK(kj_str(j, n, "s", small, sizeof small)); STREQ(small, "Gr");   /* no half "ü" */
    CHECK(!kj_num("{\"a\":", 5, "a", &v));
    CHECK(!kj_num("[1]", 3, "a", &v));
}

static void test_msg(void) {
    werk_reset_all();
    br_msg_reset();
    br_msg_set_identity("0.3.0", "waveshare_c6_amoled", "Jans Uhr");
    br_action_t act; char r[512];
    int64_t now = werk_from_civil(2026, 12, 3, 11, 30, 0);
#define APPLY(m) br_msg_apply(m, strlen(m), now, &act, r, sizeof r)

    size_t rl = APPLY("hello {\"proto\":1,\"app\":\"0.1.0\"}");
    CHECK(rl > 0); CHECK(strstr(r, "\"fw\":\"0.3.0\"") != NULL); CHECK(!strncmp(r, "hello {", 7));

    APPLY("time {\"utc\":1764759000,\"offset\":60}");
    EQ(act.type, BR_ACT_SET_TIME); EQ(act.utc, 1764759000); EQ(werk_settings()->utc_offset_min, 60);
    APPLY("time {\"utc\":12}");
    EQ(act.type, BR_ACT_NONE);

    APPLY("notify {\"id\":\"wa:1\",\"app\":\"WhatsApp\",\"title\":\"Anna\",\"body\":\"Hallo \\u00fc\"}");
    EQ(act.type, BR_ACT_UPDATED); EQ(werk_notify_count(), 1);
    STREQ(werk_notify_at(0)->body, "Hallo ü");
    uint32_t wid = werk_notify_at(0)->id;
    STREQ(br_msg_remote_note(wid), "wa:1");
    APPLY("notify {\"id\":\"wa:1\",\"app\":\"WhatsApp\",\"title\":\"Anna\",\"body\":\"2 Nachrichten\"}");
    EQ(werk_notify_count(), 1);                       /* replaced, not stacked */
    STREQ(werk_notify_at(0)->body, "2 Nachrichten");
    APPLY("notify.clear {\"id\":\"wa:1\"}");
    EQ(werk_notify_count(), 0);
    APPLY("notify {\"id\":\"x\",\"app\":\"A\",\"title\":\"t\"}");
    APPLY("notify.clear {\"all\":true}");
    EQ(werk_notify_count(), 0);
    APPLY("notify {\"title\":\"no app\"}");
    EQ(act.type, BR_ACT_NONE);

    APPLY("weather {\"city\":\"Hamburg\",\"t\":4.5,\"code\":61,\"hi\":7,\"lo\":1,\"hum\":80,\"days\":[[7,1,61],[6,0,3],[4,-2,71]]}");
    EQ(act.type, BR_ACT_UPDATED);
    EQ(werk_weather()->temp_c10, 45); EQ(werk_weather()->ndays, 3);
    EQ(werk_weather()->days[2].lo_c10, -20); STREQ(werk_weather()->city, "Hamburg");
    CHECK(werk_weather_valid(now));

    APPLY("settings {\"key\":\"brightness\",\"value\":40}");
    EQ(act.type, BR_ACT_UPDATED); EQ(werk_settings()->brightness, 40);
    APPLY("settings {\"key\":\"dnd\",\"value\":true}");
    EQ(werk_settings()->dnd, 1);
    APPLY("settings {\"key\":\"brightness\",\"value\":400}");
    EQ(act.type, BR_ACT_NONE);

    APPLY("app:de.jan.nuki s|1|Haustür");
    EQ(act.type, BR_ACT_APP); STREQ(act.id, "de.jan.nuki");
    EQ(act.text_len, strlen("s|1|Haustür")); CHECK(!memcmp(act.text, "s|1|Haustür", act.text_len));

    APPLY("install {\"name\":\"de.jan.hallo\",\"size\":2048,\"crc\":305419896}");
    EQ(act.type, BR_ACT_INSTALL); EQ(act.size, 2048); EQ(act.crc, 305419896u); STREQ(act.id, "de.jan.hallo");
    APPLY("find start");
    EQ(act.type, BR_ACT_FIND); EQ(act.text_len, 5);
    APPLY("whatever {}");
    EQ(act.type, BR_ACT_NONE);
    APPLY("");
    EQ(act.type, BR_ACT_NONE);

    rl = br_msg_health(r, sizeof r, now);
    CHECK(rl > 0); CHECK(strstr(r, "\"day\":\"2026-12-03\"") != NULL);
}

int main(void) {
    test_frames();
    test_kjson();
    test_msg();
    printf("bruecke: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
