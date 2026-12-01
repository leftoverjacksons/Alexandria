/* Palette, framebuffer and UTF-8 helpers. SPDX-License-Identifier: MIT */
#include "alx/gfx.h"
#include "alx_internal.h"

#include <string.h>

static int32_t dist2(alx_rgb a, alx_rgb b) {
    int32_t dr = (int32_t)a.r - b.r, dg = (int32_t)a.g - b.g, db = (int32_t)a.b - b.b;
    return 2 * dr * dr + 4 * dg * dg + 3 * db * db;
}

uint8_t alx_palette_nearest(const alx_palette *pal, alx_rgb c) {
    uint8_t best = 0, i;
    int32_t bd = 0x7FFFFFFF;
    for (i = 0; i < pal->count; i++) {
        int32_t d = dist2(pal->colors[i], c);
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

alx_status alx_fb_init(alx_fb *fb, uint16_t width, uint16_t height, const alx_palette *pal) {
    memset(fb, 0, sizeof *fb);
    if (!width || !height || !pal || pal->count < 2 || pal->count > ALX_PALETTE_MAX) return ALX_E_RANGE;
    fb->pixels = (uint8_t *)ALX_MALLOC((size_t)width * height);
    if (!fb->pixels) return ALX_E_NOMEM;
    memset(fb->pixels, 0, (size_t)width * height);
    fb->width = width;
    fb->height = height;
    fb->palette = pal;
    alx_fb_dirty_clear(fb);
    return ALX_OK;
}

void alx_fb_free(alx_fb *fb) {
    ALX_FREE(fb->pixels);
    fb->pixels = NULL;
}

static void mark_dirty(alx_fb *fb, int x0, int y0, int x1, int y1) {
    if (x0 < fb->dirty_x0) fb->dirty_x0 = (int16_t)x0;
    if (y0 < fb->dirty_y0) fb->dirty_y0 = (int16_t)y0;
    if (x1 > fb->dirty_x1) fb->dirty_x1 = (int16_t)x1;
    if (y1 > fb->dirty_y1) fb->dirty_y1 = (int16_t)y1;
}

void alx_fb_dirty_clear(alx_fb *fb) {
    fb->dirty_x0 = (int16_t)fb->width;
    fb->dirty_y0 = (int16_t)fb->height;
    fb->dirty_x1 = 0;
    fb->dirty_y1 = 0;
}

int alx_fb_dirty_get(const alx_fb *fb, int *x, int *y, int *w, int *h) {
    if (fb->dirty_x1 <= fb->dirty_x0 || fb->dirty_y1 <= fb->dirty_y0) return 0;
    *x = fb->dirty_x0;
    *y = fb->dirty_y0;
    *w = fb->dirty_x1 - fb->dirty_x0;
    *h = fb->dirty_y1 - fb->dirty_y0;
    return 1;
}

void alx_fb_fill_rect(alx_fb *fb, int x, int y, int w, int h, uint8_t color) {
    int x1 = x + w, y1 = y + h, row;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > fb->width) x1 = fb->width;
    if (y1 > fb->height) y1 = fb->height;
    if (x >= x1 || y >= y1) return;
    for (row = y; row < y1; row++) memset(fb->pixels + (size_t)row * fb->width + x, color, (size_t)(x1 - x));
    mark_dirty(fb, x, y, x1, y1);
}

void alx_fb_hline(alx_fb *fb, int x, int y, int w, uint8_t color) { alx_fb_fill_rect(fb, x, y, w, 1, color); }
void alx_fb_vline(alx_fb *fb, int x, int y, int h, uint8_t color) { alx_fb_fill_rect(fb, x, y, 1, h, color); }

void alx_fb_rect(alx_fb *fb, int x, int y, int w, int h, uint8_t color) {
    alx_fb_hline(fb, x, y, w, color);
    alx_fb_hline(fb, x, y + h - 1, w, color);
    alx_fb_vline(fb, x, y, h, color);
    alx_fb_vline(fb, x + w - 1, y, h, color);
}

/* Coverage LUT for (fg, bg). Intermediate levels may only use palette
 * colours lying close to the fg-bg line (e.g. greys between black and white),
 * so anti-aliasing never introduces stray hues on colour panels. */
const uint8_t *alx_fb_blend_lut(alx_fb *fb, uint8_t fg, uint8_t bg) {
    const alx_palette *pal = fb->palette;
    alx_rgb f, b;
    uint8_t ok[ALX_PALETTE_MAX];
    int i, k, slot;
    int32_t seg2;
    for (i = 0; i < ALX_BLEND_CACHE; i++)
        if (fb->blend[i].valid && fb->blend[i].fg == fg && fb->blend[i].bg == bg) return fb->blend[i].lut;
    slot = fb->blend_next;
    fb->blend_next = (uint8_t)((fb->blend_next + 1) % ALX_BLEND_CACHE);
    f = pal->colors[fg % pal->count];
    b = pal->colors[bg % pal->count];
    seg2 = dist2(f, b);
    for (k = 0; k < pal->count; k++) {
        /* Perpendicular distance of colour k from segment b->f (weighted). */
        alx_rgb c = pal->colors[k];
        double vx = 2.0 * ((double)f.r - b.r), vy = 4.0 * ((double)f.g - b.g), vz = 3.0 * ((double)f.b - b.b);
        double wx = (double)c.r - b.r, wy = (double)c.g - b.g, wz = (double)c.b - b.b;
        double vv = vx * ((double)f.r - b.r) + vy * ((double)f.g - b.g) + vz * ((double)f.b - b.b);
        double t = vv > 0 ? (vx * wx + vy * wy + vz * wz) / vv : 0;
        alx_rgb proj;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        proj.r = (uint8_t)(b.r + t * ((double)f.r - b.r) + 0.5);
        proj.g = (uint8_t)(b.g + t * ((double)f.g - b.g) + 0.5);
        proj.b = (uint8_t)(b.b + t * ((double)f.b - b.b) + 0.5);
        ok[k] = (k == fg || k == bg || (double)dist2(c, proj) * 100.0 < (double)seg2 * 1.0) ? 1 : 0;
    }
    for (i = 0; i < 16; i++) {
        alx_rgb m;
        int32_t bd = 0x7FFFFFFF;
        uint8_t best = i >= 8 ? fg : bg;
        m.r = (uint8_t)((b.r * (15 - i) + f.r * i + 7) / 15);
        m.g = (uint8_t)((b.g * (15 - i) + f.g * i + 7) / 15);
        m.b = (uint8_t)((b.b * (15 - i) + f.b * i + 7) / 15);
        for (k = 0; k < pal->count; k++) {
            int32_t d;
            if (!ok[k]) continue;
            d = dist2(pal->colors[k], m);
            if (d < bd) {
                bd = d;
                best = (uint8_t)k;
            }
        }
        fb->blend[slot].lut[i] = best;
    }
    fb->blend[slot].fg = fg;
    fb->blend[slot].bg = bg;
    fb->blend[slot].valid = 1;
    return fb->blend[slot].lut;
}

uint32_t alx_utf8_next(const char **pp, const char *end) {
    const unsigned char *p = (const unsigned char *)*pp;
    uint32_t c;
    int n, i;
    if (p >= (const unsigned char *)end) return 0;
    c = *p;
    if (c < 0x80) {
        *pp += 1;
        return c;
    }
    if ((c & 0xE0) == 0xC0) { n = 1; c &= 0x1F; }
    else if ((c & 0xF0) == 0xE0) { n = 2; c &= 0x0F; }
    else if ((c & 0xF8) == 0xF0) { n = 3; c &= 0x07; }
    else { *pp += 1; return 0xFFFD; }
    if (end - (const char *)p < n + 1) { *pp += 1; return 0xFFFD; } /* truncated */
    for (i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) { *pp += 1; return 0xFFFD; }
        c = (c << 6) | (p[i] & 0x3F);
    }
    *pp += n + 1;
    return c;
}
