/* Private: the one place gfx writes a pixel, shared by text.c and draw.c.
 * Stripe- and panel-clipped, format chosen by caps.disp_kind. */
#pragma once

#include "gfx/text.h"

/* RGB565 luminance threshold for 1-bit panels: roughly "is this lighter
 * than mid grey" (weights ~ Rec.601, on 5/6/5-bit channels scaled to 0..63). */
static inline bool gfx_px_is_light(uint16_t c) {
    unsigned r = (c >> 11) << 1, g = (c >> 5) & 0x3f, b = (c & 0x1f) << 1;
    return (r * 77 + g * 150 + b * 29) >= 32 * 256;
}

static inline void gfx_px_set(const gfx_ctx_t *ctx, int x, int y, uint16_t color) {
    const board_desc_t *b = ctx->board;
    if (x < 0 || x >= b->caps.disp_w) return;
    int local_y = y - ctx->origin_y;
    if (local_y < 0 || local_y >= ctx->height) return;
    if (b->caps.disp_kind == DISP_EINK_1BIT) {
        size_t stride = ((size_t)b->caps.disp_w + 7) / 8;
        size_t byte_i = (size_t)local_y * stride + (size_t)x / 8;
        uint8_t mask = 0x80 >> (x % 8);
        if (gfx_px_is_light(color)) ctx->fb[byte_i] |= mask;   /* white */
        else                        ctx->fb[byte_i] &= (uint8_t)~mask;
    } else {
        /* Big-endian RGB565, the byte order the QSPI panel takes as-is. */
        size_t idx = ((size_t)local_y * b->caps.disp_w + (size_t)x) * 2;
        ctx->fb[idx] = (uint8_t)(color >> 8);
        ctx->fb[idx + 1] = (uint8_t)color;
    }
}
