/*
 * Alexandria core - graphics: palettes, an indexed framebuffer, bitmap font
 * sets (docs/font-format.md) and text drawing.
 *
 * The framebuffer holds one palette index per pixel. Platforms convert it to
 * their panel's native format (e.g. 4-bit Spectra 6 codes, 1-bit mono,
 * RGB888 for the simulator) when presenting.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ALX_GFX_H
#define ALX_GFX_H

#include "alx/alx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------------------------------------------------------- palette */
#define ALX_PALETTE_MAX 16

typedef struct {
    uint8_t r, g, b;
} alx_rgb;

typedef struct {
    uint8_t count;
    alx_rgb colors[ALX_PALETTE_MAX];
} alx_palette;

/* Index of the palette colour nearest to c (perceptually weighted RGB). */
uint8_t alx_palette_nearest(const alx_palette *pal, alx_rgb c);

/* ------------------------------------------------------------ framebuffer */
#define ALX_BLEND_CACHE 8

typedef struct {
    uint16_t width, height;
    uint8_t *pixels; /* width * height palette indices, row-major */
    const alx_palette *palette;
    /* Region changed since the last alx_fb_dirty_clear (x1/y1 exclusive). */
    int16_t dirty_x0, dirty_y0, dirty_x1, dirty_y1;
    /* Coverage -> palette index tables per (fg, bg) pair. */
    struct {
        uint8_t fg, bg, valid;
        uint8_t lut[16];
    } blend[ALX_BLEND_CACHE];
    uint8_t blend_next;
} alx_fb;

alx_status alx_fb_init(alx_fb *fb, uint16_t width, uint16_t height, const alx_palette *pal);
void alx_fb_free(alx_fb *fb);
void alx_fb_fill_rect(alx_fb *fb, int x, int y, int w, int h, uint8_t color);
void alx_fb_hline(alx_fb *fb, int x, int y, int w, uint8_t color);
void alx_fb_vline(alx_fb *fb, int x, int y, int h, uint8_t color);
void alx_fb_rect(alx_fb *fb, int x, int y, int w, int h, uint8_t color); /* outline */
void alx_fb_dirty_clear(alx_fb *fb);
/* Returns 0 if nothing changed. */
int alx_fb_dirty_get(const alx_fb *fb, int *x, int *y, int *w, int *h);
/* 16-entry table mapping glyph coverage (0-15) to palette indices for text
 * of colour fg drawn over bg. Cached per framebuffer. */
const uint8_t *alx_fb_blend_lut(alx_fb *fb, uint8_t fg, uint8_t bg);

/* ------------------------------------------------------------------ fonts */
typedef enum {
    ALX_FONT_BODY = 0,
    ALX_FONT_BOLD = 1,
    ALX_FONT_ITALIC = 2,
    ALX_FONT_BOLD_ITALIC = 3,
    ALX_FONT_SMALL = 4,
    ALX_FONT_SMALL_BOLD = 5,
    ALX_FONT_H2 = 6,
    ALX_FONT_H3 = 7,
    ALX_FONT_TITLE = 8,
    ALX_FONT_UI = 9,
    ALX_FONT_UI_BOLD = 10,
    ALX_FONT_ROLE_COUNT = 11
} alx_font_role;

typedef struct alx_fontset alx_fontset;

typedef struct {
    uint8_t size;
    int16_t ascent, descent, line_height;
} alx_font_metrics;

/* Parse a font set held in memory. The data is referenced, not copied; it
 * must stay valid until alx_fontset_free. */
alx_status alx_fontset_open(alx_fontset **out, const uint8_t *data, size_t len);
/* Read a font set file into memory (owned by the font set) and parse it. */
alx_status alx_fontset_load_file(alx_fontset **out, const char *path);
void alx_fontset_free(alx_fontset *fs);

void alx_font_metrics_get(const alx_fontset *fs, alx_font_role role, alx_font_metrics *m);
/* Width in pixels of UTF-8 text. */
int alx_text_width(const alx_fontset *fs, alx_font_role role, const char *text, size_t len);
/* Number of bytes of text that fit in max_width pixels, cut at a code point
 * boundary (at least one code point if len > 0). */
size_t alx_text_fit(const alx_fontset *fs, alx_font_role role, const char *text, size_t len,
                    int max_width);
/* Draw UTF-8 text with its baseline at y. bg is the colour underneath (used
 * for anti-aliasing). Returns the pen x position after the text. */
int alx_draw_text(alx_fb *fb, const alx_fontset *fs, alx_font_role role, int x, int y_baseline,
                  const char *text, size_t len, uint8_t fg, uint8_t bg);

/* Decode one UTF-8 code point and advance *p (never past end). Invalid
 * sequences yield U+FFFD and advance one byte. */
uint32_t alx_utf8_next(const char **p, const char *end);

#ifdef __cplusplus
}
#endif

#endif /* ALX_GFX_H */
