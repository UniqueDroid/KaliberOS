/**
 * Kaliber gfx — filled shapes and color (docs/concept/unification.md,
 * wave A). Same clipping contract as gfx/text.h: panel-absolute
 * coordinates, every pixel clipped to the panel and the current stripe,
 * ink from ctx->color.
 *
 * Kept to what list menus, buttons, progress rings and simple games need;
 * no anti-aliasing, no alpha - the look stays Phase 4's job.
 */
#pragma once

#include "gfx/text.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 0xRRGGBB → RGB565. */
static inline uint16_t gfx_rgb(uint32_t rgb) {
    return (uint16_t)(((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F));
}

/* Paints the whole current stripe in ctx->color. */
void gfx_fill(const gfx_ctx_t *ctx);

void gfx_fill_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h);
void gfx_draw_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h);
/* Rectangle with rounded corners of radius r (clamped to half the
 * shorter side). The button/list-row shape. */
void gfx_fill_round_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h, int r);

void gfx_fill_circle(const gfx_ctx_t *ctx, int cx, int cy, int r);
void gfx_draw_circle(const gfx_ctx_t *ctx, int cx, int cy, int r);
/* Ring segment from angle a0 to a1 (degrees, 0 = 12 o'clock, clockwise),
 * thickness t pixels inward from radius r - progress rings and gauges. */
void gfx_draw_arc(const gfx_ctx_t *ctx, int cx, int cy, int r, int t, int a0, int a1);

/* Width in pixels str would occupy (font NULL = built-in 8x8). */
int gfx_text_width(const char *str, int scale, const gfx_font_t *font);
int gfx_text_height(int scale, const gfx_font_t *font);

#ifdef __cplusplus
}
#endif
