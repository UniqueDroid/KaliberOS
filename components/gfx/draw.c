#include <math.h>
#include <string.h>
#include "gfx/draw.h"
#include "gfx_px.h"

static bool ok(const gfx_ctx_t *ctx) { return ctx && ctx->fb && ctx->board; }

void gfx_fill_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h) {
    if (!ok(ctx) || w <= 0 || h <= 0) return;
    const board_desc_t *b = ctx->board;
    /* Clip once to panel width and the current stripe, then write rows. */
    int x0 = x < 0 ? 0 : x, x1 = x + w > b->caps.disp_w ? b->caps.disp_w : x + w;
    int y0 = y < ctx->origin_y ? ctx->origin_y : y;
    int y1 = y + h > ctx->origin_y + ctx->height ? ctx->origin_y + ctx->height : y + h;
    if (x0 >= x1 || y0 >= y1) return;
    if (b->caps.disp_kind == DISP_AMOLED_RGB565) {
        uint8_t hi = (uint8_t)(ctx->color >> 8), lo = (uint8_t)ctx->color;
        for (int yy = y0; yy < y1; yy++) {
            uint8_t *row = ctx->fb + ((size_t)(yy - ctx->origin_y) * b->caps.disp_w + (size_t)x0) * 2;
            if (hi == lo) { memset(row, hi, (size_t)(x1 - x0) * 2); continue; }
            for (int xx = x0; xx < x1; xx++) { *row++ = hi; *row++ = lo; }
        }
        return;
    }
    for (int yy = y0; yy < y1; yy++)
        for (int xx = x0; xx < x1; xx++) gfx_px_set(ctx, xx, yy, ctx->color);
}

void gfx_fill(const gfx_ctx_t *ctx) {
    if (!ok(ctx)) return;
    gfx_fill_rect(ctx, 0, ctx->origin_y, ctx->board->caps.disp_w, ctx->height);
}

void gfx_draw_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h) {
    if (!ok(ctx) || w <= 0 || h <= 0) return;
    gfx_fill_rect(ctx, x, y, w, 1);
    gfx_fill_rect(ctx, x, y + h - 1, w, 1);
    gfx_fill_rect(ctx, x, y, 1, h);
    gfx_fill_rect(ctx, x + w - 1, y, 1, h);
}

/* Horizontal half-width of a disc of radius r at vertical offset dy,
 * matching gfx_fill_circle's x*x + y*y <= r*r + r rule (the "+ r" rounds
 * the outline so small circles don't look diamond-shaped). */
static int disc_span(int r, int dy) {
    int lim = r * r + r - dy * dy;
    if (lim < 0) return -1;
    int dx = (int)sqrtf((float)lim);
    while ((dx + 1) * (dx + 1) <= lim) dx++;
    while (dx * dx > lim) dx--;
    return dx;
}

void gfx_fill_round_rect(const gfx_ctx_t *ctx, int x, int y, int w, int h, int r) {
    if (!ok(ctx) || w <= 0 || h <= 0) return;
    if (r < 0) r = 0;
    if (r > w / 2) r = w / 2;
    if (r > h / 2) r = h / 2;
    if (r == 0) { gfx_fill_rect(ctx, x, y, w, h); return; }
    gfx_fill_rect(ctx, x, y + r, w, h - 2 * r);
    for (int i = 0; i < r; i++) {
        int dy = r - i;                         /* distance above the corner centers */
        int dx = disc_span(r, dy);
        if (dx < 0) continue;
        int inset = r - dx;
        gfx_fill_rect(ctx, x + inset, y + i, w - 2 * inset, 1);
        gfx_fill_rect(ctx, x + inset, y + h - 1 - i, w - 2 * inset, 1);
    }
}

void gfx_fill_circle(const gfx_ctx_t *ctx, int cx, int cy, int r) {
    if (!ok(ctx) || r < 0) return;
    for (int dy = -r; dy <= r; dy++) {
        int dx = disc_span(r, dy);
        if (dx >= 0) gfx_fill_rect(ctx, cx - dx, cy + dy, 2 * dx + 1, 1);
    }
}

void gfx_draw_circle(const gfx_ctx_t *ctx, int cx, int cy, int r) {
    gfx_draw_arc(ctx, cx, cy, r, 1, 0, 360);
}

void gfx_draw_arc(const gfx_ctx_t *ctx, int cx, int cy, int r, int t, int a0, int a1) {
    if (!ok(ctx) || r <= 0 || t <= 0 || a1 <= a0) return;
    if (t > r) t = r;
    bool full = a1 - a0 >= 360;
    /* normalize a0 into [0,360), keep the span */
    int span = a1 - a0;
    a0 %= 360; if (a0 < 0) a0 += 360;
    float outer = (float)r * r + r, inner = (float)(r - t) * (r - t) + (r - t);
    if (t == r) inner = -1.0f;
    /* Only scan the rows of the current stripe. */
    int ymin = cy - r, ymax = cy + r;
    if (ymin < ctx->origin_y) ymin = ctx->origin_y;
    if (ymax > ctx->origin_y + ctx->height - 1) ymax = ctx->origin_y + ctx->height - 1;
    for (int y = ymin; y <= ymax; y++) {
        int dy = y - cy;
        for (int dx = -r; dx <= r; dx++) {
            float d2 = (float)dx * dx + (float)dy * dy;
            if (d2 > outer || d2 <= inner) continue;
            if (!full) {
                /* 0° = up, clockwise: atan2(dx, -dy). */
                float a = atan2f((float)dx, (float)-dy) * 57.29578f;
                if (a < 0) a += 360.0f;
                float rel = a - (float)a0;
                if (rel < 0) rel += 360.0f;
                if (rel > (float)span) continue;
            }
            gfx_px_set(ctx, cx + dx, y, ctx->color);
        }
    }
}

int gfx_text_width(const char *str, int scale, const gfx_font_t *font) {
    if (!str) return 0;
    if (scale < 1) scale = 1;
    int w = font ? font->width : 8;
    return (int)strlen(str) * w * scale;
}

int gfx_text_height(int scale, const gfx_font_t *font) {
    if (scale < 1) scale = 1;
    return (font ? font->height : 8) * scale;
}

static const gfx_font_backend_t *s_backend;
void gfx_set_font_backend(const gfx_font_backend_t *b) { s_backend = b; }
const gfx_font_backend_t *gfx_font_backend(void) { return s_backend; }
