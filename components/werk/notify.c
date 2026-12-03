#include <string.h>
#include "werk/notify.h"

#define NOTIFY_MAGIC   0x4b46544eu  /* "NTFK" */
#define NOTIFY_VERSION 1

/* Ring: N[head] is the next slot to write; newest is head-1. */
typedef struct {
    werk_notification_t n[WERK_NOTIFY_MAX];
    int      head, count;
    uint32_t next_id;
} ring_t;
static ring_t R;

void werk_utf8_copy(char *dst, const char *src, size_t cap) {
    if (!dst || cap == 0) return;
    size_t n = 0;
    if (src) {
        size_t len = strlen(src);
        n = len < cap - 1 ? len : cap - 1;
        /* Back off over continuation bytes (10xxxxxx) so a multi-byte
         * sequence cut by the limit is dropped whole, not half-stored. */
        if (n < len) {
            while (n > 0 && ((unsigned char)src[n] & 0xC0) == 0x80) n--;
        }
        memcpy(dst, src, n);
    }
    dst[n] = '\0';
    /* Control characters (newline aside) never reach a renderer. */
    for (size_t i = 0; i < n; i++)
        if ((unsigned char)dst[i] < 0x20 && dst[i] != '\n') dst[i] = ' ';
}

void werk_notify_reset(void) { memset(&R, 0, sizeof R); R.next_id = 1; }

static int slot_of(int i) {   /* i = 0 newest */
    return ((R.head - 1 - i) % WERK_NOTIFY_MAX + WERK_NOTIFY_MAX) % WERK_NOTIFY_MAX;
}

uint32_t werk_notify_post(int64_t now, const char *app, const char *title, const char *body) {
    if (R.next_id == 0) R.next_id = 1;
    werk_notification_t *e = &R.n[R.head];
    memset(e, 0, sizeof *e);
    e->id = R.next_id++;
    e->ts = now;
    werk_utf8_copy(e->app, app, sizeof e->app);
    werk_utf8_copy(e->title, title, sizeof e->title);
    werk_utf8_copy(e->body, body, sizeof e->body);
    R.head = (R.head + 1) % WERK_NOTIFY_MAX;
    if (R.count < WERK_NOTIFY_MAX) R.count++;
    werk_mark_dirty(WERK_SVC_NOTIFY);
    return e->id;
}

int werk_notify_count(void) { return R.count; }

int werk_notify_unread(void) {
    int u = 0;
    for (int i = 0; i < R.count; i++) u += !R.n[slot_of(i)].read;
    return u;
}

const werk_notification_t *werk_notify_at(int i) {
    return (i >= 0 && i < R.count) ? &R.n[slot_of(i)] : NULL;
}

static int index_of(uint32_t id) {
    if (!id) return -1;
    for (int i = 0; i < R.count; i++) if (R.n[slot_of(i)].id == id) return i;
    return -1;
}

const werk_notification_t *werk_notify_find(uint32_t id) {
    int i = index_of(id);
    return i < 0 ? NULL : &R.n[slot_of(i)];
}

bool werk_notify_mark_read(uint32_t id) {
    int i = index_of(id);
    if (i < 0) return false;
    if (!R.n[slot_of(i)].read) { R.n[slot_of(i)].read = true; werk_mark_dirty(WERK_SVC_NOTIFY); }
    return true;
}

void werk_notify_mark_all_read(void) {
    for (int i = 0; i < R.count; i++) R.n[slot_of(i)].read = true;
    werk_mark_dirty(WERK_SVC_NOTIFY);
}

bool werk_notify_dismiss(uint32_t id) {
    int idx = index_of(id);
    if (idx < 0) return false;
    /* Close the gap: shift every older entry one step newer. */
    for (int i = idx; i < R.count - 1; i++) R.n[slot_of(i)] = R.n[slot_of(i + 1)];
    memset(&R.n[slot_of(R.count - 1)], 0, sizeof R.n[0]);
    /* Older entries moved one step newer, so the newest end (head) is
     * untouched and only the oldest position falls off. */
    R.count--;
    werk_mark_dirty(WERK_SVC_NOTIFY);
    return true;
}

void werk_notify_clear(void) {
    uint32_t keep = R.next_id;
    werk_notify_reset();
    R.next_id = keep;
    werk_mark_dirty(WERK_SVC_NOTIFY);
}

size_t werk_notify_save(uint8_t *buf, size_t cap) {
    return werk_blob_write(buf, cap, NOTIFY_MAGIC, NOTIFY_VERSION, &R, sizeof R);
}

bool werk_notify_load(const uint8_t *buf, size_t len) {
    ring_t tmp;
    if (!werk_blob_read(buf, len, NOTIFY_MAGIC, NOTIFY_VERSION, &tmp, sizeof tmp)) return false;
    if (tmp.head < 0 || tmp.head >= WERK_NOTIFY_MAX || tmp.count < 0 || tmp.count > WERK_NOTIFY_MAX)
        return false;
    for (int i = 0; i < WERK_NOTIFY_MAX; i++) {
        tmp.n[i].app[WERK_NOTIFY_APP_MAX - 1] = '\0';
        tmp.n[i].title[WERK_NOTIFY_TITLE_MAX - 1] = '\0';
        tmp.n[i].body[WERK_NOTIFY_BODY_MAX - 1] = '\0';
    }
    R = tmp;
    return true;
}
