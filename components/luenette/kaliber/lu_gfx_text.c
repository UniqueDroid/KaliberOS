/* SPDX-License-Identifier: GPL-2.0-only */
/* gfx text backend on the Lünette fonts (Inter, 4 bpp): JS Complications
 * draw their jw.ui text with the same antialiased type as the LVGL
 * screens, straight into the launcher's stripes - no LVGL objects, no
 * full-frame buffer. Glyphs come from the fonts' own tables
 * (lv_font_fmt_txt), blended against what's already in the stripe. */
#include <string.h>
#include "lvgl.h"
#include "gfx/text.h"
#include "../ui/ow_widgets.h"
#include "luenette.h"

static const lv_font_t *font_of(gfx_size_t s) {
    switch (s) {
    case GFX_SIZE_SMALL:  return &ow_font_20;
    case GFX_SIZE_LARGE:  return &ow_font_40;
    case GFX_SIZE_DIGITS: return &ow_font_64;
    default:              return &ow_font_28;
    }
}

/* Next code point of a UTF-8 string; malformed bytes read as '?'. */
static uint32_t next_cp(const char **p) {
    const uint8_t *s = (const uint8_t *)*p;
    uint32_t c = s[0];
    int n = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (n < 0) { (*p)++; return '?'; }
    if (n) c &= 0x3F >> n;
    for (int i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) { *p += i; return '?'; }
        c = c << 6 | (s[i] & 0x3F);
    }
    *p += n + 1;
    return c;
}

static int width(const char *str, gfx_size_t size) {
    const lv_font_t *f = font_of(size);
    int w = 0;
    while (*str) {
        uint32_t c = next_cp(&str);
        const char *peek = str;
        uint32_t nx = *peek ? next_cp(&peek) : 0;
        w += (int)lv_font_get_glyph_width(f, c, nx);
    }
    return w;
}

static int line_height(gfx_size_t size) { return lv_font_get_line_height(font_of(size)); }

static void blend(const gfx_ctx_t *ctx, int x, int y, uint16_t color, uint8_t a) {
    const board_desc_t *b = ctx->board;
    if (!a || x < 0 || x >= b->caps.disp_w) return;
    int ly = y - ctx->origin_y;
    if (ly < 0 || ly >= ctx->height) return;
    if (b->caps.disp_kind == DISP_EINK_1BIT) {   /* no grey on paper: threshold */
        if (a < 128) return;
        size_t stride = ((size_t)b->caps.disp_w + 7) / 8, i = (size_t)ly * stride + (size_t)x / 8;
        uint8_t m = 0x80 >> (x % 8);
        bool light = ((color >> 11) + ((color >> 5) & 0x3F) / 2 + (color & 0x1F)) > 46;
        if (light) ctx->fb[i] |= m; else ctx->fb[i] &= (uint8_t)~m;
        return;
    }
    uint8_t *p = ctx->fb + ((size_t)ly * b->caps.disp_w + (size_t)x) * 2;
    if (a >= 250) { p[0] = (uint8_t)(color >> 8); p[1] = (uint8_t)color; return; }
    uint16_t bg = (uint16_t)(p[0] << 8 | p[1]);
    unsigned r = ((color >> 11) * a + (bg >> 11) * (255u - a)) / 255u;
    unsigned g = (((color >> 5) & 0x3F) * a + ((bg >> 5) & 0x3F) * (255u - a)) / 255u;
    unsigned bl = ((color & 0x1F) * a + (bg & 0x1F) * (255u - a)) / 255u;
    uint16_t out = (uint16_t)(r << 11 | g << 5 | bl);
    p[0] = (uint8_t)(out >> 8); p[1] = (uint8_t)out;
}

static void draw(const gfx_ctx_t *ctx, int x, int y, const char *str, gfx_size_t size, uint16_t color) {
    const lv_font_t *f = font_of(size);
    int base = f->line_height - f->base_line;   /* baseline, from the top of the line box */
    /* Whole line outside this stripe: nothing to do. */
    if (y + f->line_height <= ctx->origin_y || y >= ctx->origin_y + ctx->height) return;
    int pen = x;
    while (*str) {
        uint32_t c = next_cp(&str);
        const char *peek = str;
        uint32_t nx = *peek ? next_cp(&peek) : 0;
        lv_font_glyph_dsc_t g;
        if (!lv_font_get_glyph_dsc(f, &g, c, nx)) { pen += f->line_height / 3; continue; }
        const lv_font_t *rf = g.resolved_font ? g.resolved_font : f;
        const lv_font_fmt_txt_dsc_t *fd = (const lv_font_fmt_txt_dsc_t *)rf->dsc;
        if (g.box_w && g.box_h && fd && fd->bitmap_format == LV_FONT_FMT_TXT_PLAIN) {
            const uint8_t *bits = fd->glyph_bitmap + fd->glyph_dsc[g.gid.index].bitmap_index;
            int bpp = fd->bpp, gx = pen + g.ofs_x, gy = y + base - g.box_h - g.ofs_y;
            uint32_t bit = 0;
            for (int row = 0; row < g.box_h; row++) {
                if (g.stride) bit = (uint32_t)row * g.stride * 8;
                for (int col = 0; col < g.box_w; col++, bit += (uint32_t)bpp) {
                    uint8_t byte = bits[bit >> 3];
                    unsigned v = (byte >> (8 - bpp - (bit & 7))) & ((1u << bpp) - 1);
                    blend(ctx, gx + col, gy + row, color, (uint8_t)(v * 255u / ((1u << bpp) - 1)));
                }
            }
        }
        pen += g.adv_w;
    }
}

static const gfx_font_backend_t BACKEND = { width, line_height, draw };

void lu_gfx_text_install(void) { gfx_set_font_backend(&BACKEND); }
