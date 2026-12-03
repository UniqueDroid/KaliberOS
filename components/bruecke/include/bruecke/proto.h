/**
 * Brücke frame layer (docs/concept/bruecke-protocol.md §4). Pure C, no
 * ESP-IDF, host-tested (tests/host/test_bruecke.c). The same rules are
 * implemented in KaliberLink (Kotlin, app/.../proto/Frames.kt).
 *
 *   byte 0    version (BR_VERSION)
 *   byte 1    flags (BR_F_*)
 *   byte 2-3  message sequence number, little endian
 *   byte 4-5  fragment index, little endian
 *   byte 6..  payload fragment
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define BR_VERSION   1
#define BR_HDR       6
#define BR_MSG_MAX   4096          /* reassembled plain message */
#define BR_ACK_EVERY 16            /* bulk: ACK_REQ on every 16th fragment */

#define BR_F_FIRST   0x01
#define BR_F_LAST    0x02
#define BR_F_ACK_REQ 0x04
#define BR_F_ACK     0x08
#define BR_F_BULK    0x10

typedef struct {
    /* A complete plain message ("<channel> <payload>"), NUL-terminated. */
    void (*message)(void *user, const char *msg, size_t len);
    /* Bulk data in order; return false to abort the transfer. */
    bool (*bulk_data)(void *user, const uint8_t *data, size_t len);
    /* Bulk finished (ok = all fragments arrived) or aborted. */
    void (*bulk_end)(void *user, bool ok);
    /* Send a frame back (acks). */
    void (*send_frame)(void *user, const uint8_t *frame, size_t len);
} br_rx_cb_t;

typedef struct {
    const br_rx_cb_t *cb;
    void   *user;
    /* plain message reassembly */
    uint16_t seq;
    uint16_t next_frag;
    size_t   len;
    bool     active;
    char     buf[BR_MSG_MAX + 1];
    /* bulk stream */
    bool     bulk_active;
    uint16_t bulk_seq;
    uint16_t bulk_next;
} br_rx_t;

void br_rx_init(br_rx_t *rx, const br_rx_cb_t *cb, void *user);
/* Feed one received frame. Malformed or out-of-order frames are dropped
 * (a plain message is then lost as a whole; bulk answers with an ACK of
 * the last good fragment so the sender resends from there). */
void br_rx_frame(br_rx_t *rx, const uint8_t *frame, size_t len);

/* Split a plain message into frames of at most `mtu` bytes (header
 * included) and hand each to emit. Returns the number of frames, 0 on
 * error (mtu too small, message too long). */
int br_tx_message(uint16_t seq, const char *msg, size_t len, size_t mtu,
                  void (*emit)(void *user, const uint8_t *frame, size_t len), void *user);

/* Build one ACK frame for (seq, frag) into out[BR_HDR]. */
void br_ack_frame(uint16_t seq, uint16_t frag, uint8_t out[BR_HDR]);
