/* Host tests for gfx/draw.c: clipping, stripes, color formats. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gfx/draw.h"

static int fails, checks;
#define EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); checks++; \
    if (_a != _b) { fails++; printf("FAIL %s:%d: %s == %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

static const board_desc_t C6 = { .name = "c6", .caps = { .disp_w = 41, .disp_h = 50, .disp_kind = DISP_AMOLED_RGB565 } };
static const board_desc_t EINK = { .name = "eink", .caps = { .disp_w = 20, .disp_h = 20, .disp_kind = DISP_EINK_1BIT } };

static uint16_t px565(const uint8_t *fb, int w, int x, int y) {
    size_t i = ((size_t)y * w + x) * 2;
    return (uint16_t)(fb[i] << 8 | fb[i + 1]);
}

static int count565(const uint8_t *fb, int w, int h, uint16_t c) {
    int n = 0;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) n += px565(fb, w, x, y) == c;
    return n;
}

int main(void) {
    EQ(gfx_rgb(0xFF0000), 0xF800);
    EQ(gfx_rgb(0x00FF00), 0x07E0);
    EQ(gfx_rgb(0x0000FF), 0x001F);
    EQ(gfx_rgb(0xFFFFFF), 0xFFFF);

    /* full panel */
    size_t sz = 41 * 50 * 2;
    uint8_t *fb = calloc(1, sz);
    gfx_ctx_t c = { fb, &C6, 0, 50, 0 };
    c.color = 0x1234;
    gfx_fill_rect(&c, -5, -5, 10, 10);          /* clipped to 5x5 */
    EQ(count565(fb, 41, 50, 0x1234), 25);
    EQ(px565(fb, 41, 4, 4), 0x1234);
    EQ(px565(fb, 41, 5, 5), 0);
    memset(fb, 0, sz);
    gfx_fill_rect(&c, 38, 48, 10, 10);          /* right/bottom edge */
    EQ(count565(fb, 41, 50, 0x1234), 3 * 2);
    memset(fb, 0, sz);
    gfx_draw_rect(&c, 1, 1, 10, 5);
    EQ(count565(fb, 41, 50, 0x1234), 2 * 10 + 2 * 3);

    /* stripes: drawing a circle stripe by stripe == drawing it at once */
    memset(fb, 0, sz);
    c.color = 0xFFFF;
    gfx_fill_circle(&c, 20, 25, 15);
    int whole = count565(fb, 41, 50, 0xFFFF);
    uint8_t *ref = malloc(sz);
    memcpy(ref, fb, sz);
    memset(fb, 0, sz);
    int total = 0, mismatch = 0;
    for (int oy = 0; oy < 50; oy += 8) {
        int h = oy + 8 > 50 ? 50 - oy : 8;
        uint8_t stripe[41 * 8 * 2];
        memset(stripe, 0, sizeof stripe);
        gfx_ctx_t s = { stripe, &C6, oy, h, 0xFFFF };
        gfx_fill_circle(&s, 20, 25, 15);
        for (int y = 0; y < h; y++) for (int x = 0; x < 41; x++) {
            uint16_t v = px565(stripe, 41, x, y);
            total += v == 0xFFFF;
            mismatch += v != px565(ref, 41, x, oy + y);
        }
    }
    EQ(total, whole);
    EQ(mismatch, 0);
    /* roughly pi r^2 */
    if (whole < 650 || whole > 780) { fails++; printf("FAIL circle area %d\n", whole); }
    checks++;

    /* round rect: symmetric, never wider than the box */
    memset(fb, 0, sz);
    gfx_fill_round_rect(&c, 2, 2, 30, 20, 8);
    int left = 0, right = 0;
    for (int y = 0; y < 50; y++) for (int x = 0; x < 41; x++) if (px565(fb, 41, x, y)) {
        if (x < 2 || x > 31 || y < 2 || y > 21) { fails++; printf("FAIL rr out of box %d,%d\n", x, y); }
        if (x < 17) left++; else right++;
    }
    EQ(left, right);
    EQ(px565(fb, 41, 2, 2), 0);                 /* corner is cut */
    EQ(px565(fb, 41, 2, 11), 0xFFFF);           /* side is full */

    /* arc: a quarter ring has about a quarter of the full ring's pixels */
    memset(fb, 0, sz);
    gfx_draw_arc(&c, 20, 25, 18, 4, 0, 360);
    int ring = count565(fb, 41, 50, 0xFFFF);
    memset(fb, 0, sz);
    gfx_draw_arc(&c, 20, 25, 18, 4, 0, 90);
    int q = count565(fb, 41, 50, 0xFFFF);
    if (q < ring / 4 - 12 || q > ring / 4 + 12) { fails++; printf("FAIL arc quarter %d of %d\n", q, ring); }
    checks++;
    /* the quarter starting at 12 o'clock lies in the upper-right quadrant */
    int wrong = 0;
    for (int y = 0; y < 50; y++) for (int x = 0; x < 41; x++)
        if (px565(fb, 41, x, y) && (x < 20 || y > 25)) wrong++;
    EQ(wrong, 0);

    /* e-ink: white ink sets bits, black clears them */
    uint8_t e[(20 + 7) / 8 * 20];
    memset(e, 0, sizeof e);
    gfx_ctx_t ec = { e, &EINK, 0, 20, 0xFFFF };
    gfx_fill_rect(&ec, 0, 0, 8, 1);
    EQ(e[0], 0xFF);
    ec.color = gfx_rgb(0x202020);
    gfx_fill_rect(&ec, 0, 0, 4, 1);
    EQ(e[0], 0x0F);
    ec.color = gfx_rgb(0xC0C0C0);               /* light grey reads as white */
    gfx_fill_rect(&ec, 0, 0, 2, 1);
    EQ(e[0], 0xCF);

    EQ(gfx_text_width("abc", 2, NULL), 48);
    EQ(gfx_text_width("abc", 1, &gfx_font_16), 3 * gfx_font_16.width);
    EQ(gfx_text_height(3, NULL), 24);

    free(fb);
    free(ref);
    printf("gfx: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
