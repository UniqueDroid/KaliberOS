/**
 * Brücke message layer (docs/concept/bruecke-protocol.md §5): applies a
 * reassembled "<channel> <payload>" message to Werk, or tells the caller
 * what else to do with it. Pure C on Werk, host-tested; runs on js_task
 * (the launcher calls it for EV_BRIDGE), never on the BLE task.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BR_PROTO 1

typedef enum {
    BR_ACT_NONE = 0,
    BR_ACT_UPDATED,      /* Werk state changed (notify/weather/settings): refresh UI */
    BR_ACT_SET_TIME,     /* utc + offset applied to settings; caller sets the clock */
    BR_ACT_APP,          /* app:<id> text for that app (id, text)               */
    BR_ACT_FIND,         /* text = "start" | "stop"                              */
    BR_ACT_MUSIC,        /* text = JSON music state                             */
    BR_ACT_STORE,        /* text = catalogue JSON                               */
    BR_ACT_INSTALL,      /* bulk follows: name, size, crc                       */
    BR_ACT_OTA,          /* bulk follows: size, crc                             */
} br_act_type_t;

typedef struct {
    br_act_type_t type;
    int64_t       utc;
    char          id[64];      /* app id, or package name for install */
    const char   *text;        /* points into the message                */
    size_t        text_len;
    uint32_t      size, crc;
} br_action_t;

/* What `hello` answers with. */
void br_msg_set_identity(const char *fw, const char *board, const char *name);

/* Apply one message. now = local seconds (werk_port_now()). Writes an
 * answer message into reply (e.g. to hello) and returns its length, 0 if
 * none. act describes anything the caller must do on top. */
size_t br_msg_apply(const char *msg, size_t len, int64_t now, br_action_t *act,
                    char *reply, size_t reply_cap);

/* Phone-side id of a Werk notification (to send notify.clear when the
 * user dismisses it on the watch); NULL if it didn't come from the phone. */
const char *br_msg_remote_note(uint32_t werk_id);

/* "health {...}" with today's numbers, for the daily export. */
size_t br_msg_health(char *out, size_t cap, int64_t now);

/* Forget the notification id mapping (new connection to a new phone). */
void br_msg_reset(void);
