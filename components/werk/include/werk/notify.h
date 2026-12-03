/**
 * werk/notify — notification store.
 *
 * A fixed ring of the newest WERK_NOTIFY_MAX entries; the oldest drops
 * out when full. Producers: the Brücke companion bridge (wave C) and
 * net_svc's POST /notify (testable today), plus apps with the `notify`
 * permission posting their own. Ids are monotonically increasing and
 * never reused within one boot, so a stale id from JS can't hit a newer
 * entry that happens to occupy the same slot.
 */
#pragma once

#include "werk/werk.h"

#ifdef __cplusplus
extern "C" {
#endif

#define WERK_NOTIFY_MAX       16
#define WERK_NOTIFY_APP_MAX   24
#define WERK_NOTIFY_TITLE_MAX 40
#define WERK_NOTIFY_BODY_MAX  160

typedef struct {
    uint32_t id;               /* 0 = empty slot                              */
    int64_t  ts;               /* local secs                                  */
    bool     read;
    char     app[WERK_NOTIFY_APP_MAX];     /* source, e.g. "Signal"           */
    char     title[WERK_NOTIFY_TITLE_MAX];
    char     body[WERK_NOTIFY_BODY_MAX];
} werk_notification_t;

void     werk_notify_reset(void);
/* Returns the new id. Strings are truncated (UTF-8 safe) to their field. */
uint32_t werk_notify_post(int64_t now, const char *app, const char *title, const char *body);
int      werk_notify_count(void);
int      werk_notify_unread(void);
/* i = 0 is the newest. NULL if out of range. */
const werk_notification_t *werk_notify_at(int i);
const werk_notification_t *werk_notify_find(uint32_t id);
bool     werk_notify_mark_read(uint32_t id);
void     werk_notify_mark_all_read(void);
bool     werk_notify_dismiss(uint32_t id);
void     werk_notify_clear(void);

size_t werk_notify_save(uint8_t *buf, size_t cap);
bool   werk_notify_load(const uint8_t *buf, size_t len);

/* Truncates src into dst (cap bytes incl. NUL) without splitting a UTF-8
 * sequence. Shared by every Werk service that stores user text. */
void werk_utf8_copy(char *dst, const char *src, size_t cap);

#ifdef __cplusplus
}
#endif
