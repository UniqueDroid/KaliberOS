#include <string.h>
#include "bruecke/proto.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void wr_hdr(uint8_t *f, uint8_t flags, uint16_t seq, uint16_t frag) {
    f[0] = BR_VERSION; f[1] = flags;
    f[2] = (uint8_t)seq; f[3] = (uint8_t)(seq >> 8);
    f[4] = (uint8_t)frag; f[5] = (uint8_t)(frag >> 8);
}

void br_rx_init(br_rx_t *rx, const br_rx_cb_t *cb, void *user) {
    memset(rx, 0, sizeof *rx);
    rx->cb = cb;
    rx->user = user;
}

void br_ack_frame(uint16_t seq, uint16_t frag, uint8_t out[BR_HDR]) { wr_hdr(out, BR_F_ACK, seq, frag); }

static void ack(br_rx_t *rx, uint16_t seq, uint16_t frag) {
    uint8_t f[BR_HDR];
    br_ack_frame(seq, frag, f);
    if (rx->cb->send_frame) rx->cb->send_frame(rx->user, f, sizeof f);
}

static void bulk_frame(br_rx_t *rx, uint8_t flags, uint16_t seq, uint16_t frag, const uint8_t *p, size_t n) {
    if (flags & BR_F_FIRST) {
        if (rx->bulk_active && rx->cb->bulk_end) rx->cb->bulk_end(rx->user, false);   /* restarted */
        if (frag != 0) return;
        rx->bulk_active = true;
        rx->bulk_seq = seq;
        rx->bulk_next = 0;
    }
    if (!rx->bulk_active || seq != rx->bulk_seq) return;
    if (frag != rx->bulk_next) {
        /* gap: tell the sender where we are (last good = next - 1) */
        ack(rx, seq, (uint16_t)(rx->bulk_next - 1));
        return;
    }
    if (n && rx->cb->bulk_data && !rx->cb->bulk_data(rx->user, p, n)) {
        rx->bulk_active = false;
        if (rx->cb->bulk_end) rx->cb->bulk_end(rx->user, false);
        return;
    }
    rx->bulk_next++;
    if ((flags & BR_F_ACK_REQ) || (flags & BR_F_LAST)) ack(rx, seq, frag);
    if (flags & BR_F_LAST) {
        rx->bulk_active = false;
        if (rx->cb->bulk_end) rx->cb->bulk_end(rx->user, true);
    }
}

void br_rx_frame(br_rx_t *rx, const uint8_t *f, size_t n) {
    if (n < BR_HDR || f[0] != BR_VERSION) return;
    uint8_t flags = f[1];
    uint16_t seq = rd16(f + 2), frag = rd16(f + 4);
    const uint8_t *p = f + BR_HDR;
    size_t pl = n - BR_HDR;
    if (flags & BR_F_ACK) return;   /* the watch only sends bulk, never receives acks for it */
    if (flags & BR_F_BULK) { bulk_frame(rx, flags, seq, frag, p, pl); return; }

    if (flags & BR_F_FIRST) {
        if (frag != 0) { rx->active = false; return; }
        rx->active = true; rx->seq = seq; rx->next_frag = 0; rx->len = 0;
    }
    if (!rx->active || seq != rx->seq || frag != rx->next_frag) { rx->active = false; return; }
    if (rx->len + pl > BR_MSG_MAX) { rx->active = false; return; }
    memcpy(rx->buf + rx->len, p, pl);
    rx->len += pl;
    rx->next_frag++;
    if (flags & BR_F_LAST) {
        rx->active = false;
        rx->buf[rx->len] = 0;
        if (rx->cb->message) rx->cb->message(rx->user, rx->buf, rx->len);
    }
}

int br_tx_message(uint16_t seq, const char *msg, size_t len, size_t mtu,
                  void (*emit)(void *, const uint8_t *, size_t), void *user) {
    if (mtu <= BR_HDR || len > BR_MSG_MAX) return 0;
    size_t chunk = mtu - BR_HDR;
    uint8_t f[BR_HDR + 512];
    if (chunk > 512) chunk = 512;
    int frames = 0;
    size_t off = 0;
    do {
        size_t n = len - off < chunk ? len - off : chunk;
        uint8_t flags = (off == 0 ? BR_F_FIRST : 0) | (off + n >= len ? BR_F_LAST : 0);
        wr_hdr(f, flags, seq, (uint16_t)frames);
        memcpy(f + BR_HDR, msg + off, n);
        emit(user, f, BR_HDR + n);
        off += n;
        frames++;
    } while (off < len);
    return frames;
}
