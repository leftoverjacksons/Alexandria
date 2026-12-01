/* Font sets (docs/font-format.md): loading, glyph lookup, measuring, drawing.
 * SPDX-License-Identifier: MIT */
#include "alx/gfx.h"
#include "alx_internal.h"

#include <stdio.h>
#include <string.h>

#define FONT_HEADER 16u
#define FACE_SIZE 36u
#define RANGE_SIZE 12u
#define GLYPH_SIZE 12u

typedef struct {
    int present;
    uint8_t size, bpp;
    int16_t ascent, descent, line_height;
    const uint8_t *ranges;
    uint32_t range_count;
    const uint8_t *glyphs;
    uint32_t glyph_count;
    const uint8_t *bitmap;
    uint32_t bitmap_len;
} face_t;

struct alx_fontset {
    const uint8_t *data;
    size_t len;
    uint8_t *owned;
    face_t faces[ALX_FONT_ROLE_COUNT];
};

/* Role fallback chain (docs/font-format.md §4); -1 ends the chain. */
static const int8_t FALLBACK[ALX_FONT_ROLE_COUNT] = {
    -1,                 /* body */
    ALX_FONT_BODY,      /* bold */
    ALX_FONT_BODY,      /* italic */
    ALX_FONT_BOLD,      /* bold_italic */
    ALX_FONT_BODY,      /* small */
    ALX_FONT_SMALL,     /* small_bold */
    ALX_FONT_BOLD,      /* h2 */
    ALX_FONT_BOLD,      /* h3 */
    ALX_FONT_H2,        /* title */
    ALX_FONT_BODY,      /* ui */
    ALX_FONT_BOLD,      /* ui_bold */
};

typedef struct {
    const face_t *face;
    const uint8_t *g; /* glyph record */
} glyph_ref;

static const uint8_t *face_lookup(const face_t *f, uint32_t cp) {
    uint32_t lo = 0, hi = f->range_count;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        const uint8_t *r = f->ranges + mid * RANGE_SIZE;
        uint32_t first = alx_rd32(r), count = alx_rd16(r + 4);
        if (cp < first) hi = mid;
        else if (cp >= first + count) lo = mid + 1;
        else return f->glyphs + (alx_rd32(r + 8) + (cp - first)) * GLYPH_SIZE;
    }
    return NULL;
}

/* The face used for metrics of a role: the role's own, else its fallback. */
static const face_t *role_face(const alx_fontset *fs, int role) {
    while (role >= 0) {
        if (fs->faces[role].present) return &fs->faces[role];
        role = FALLBACK[role];
    }
    return &fs->faces[ALX_FONT_BODY];
}

static glyph_ref find_glyph(const alx_fontset *fs, int role, uint32_t cp) {
    static const uint32_t substitutes[2] = {0xFFFD, '?'};
    glyph_ref ref;
    int attempt, r;
    for (attempt = 0; attempt < 3; attempt++) {
        uint32_t c = attempt == 0 ? cp : substitutes[attempt - 1];
        for (r = role; r >= 0; r = FALLBACK[r]) {
            const face_t *f = &fs->faces[r];
            const uint8_t *g;
            if (!f->present) continue;
            g = face_lookup(f, c);
            if (g) {
                ref.face = f;
                ref.g = g;
                return ref;
            }
        }
    }
    ref.face = NULL;
    ref.g = NULL;
    return ref;
}

alx_status alx_fontset_open(alx_fontset **out, const uint8_t *data, size_t len) {
    alx_fontset *fs;
    uint32_t n, i, j;
    *out = NULL;
    if (len < FONT_HEADER || memcmp(data, "ALXFONT\0", 8) != 0) return ALX_E_FORMAT;
    if (alx_rd16(data + 8) != 1) return ALX_E_FORMAT;
    n = alx_rd16(data + 10);
    if ((uint64_t)FONT_HEADER + (uint64_t)n * FACE_SIZE > len) return ALX_E_CORRUPT;
    fs = (alx_fontset *)ALX_MALLOC(sizeof *fs);
    if (!fs) return ALX_E_NOMEM;
    memset(fs, 0, sizeof *fs);
    fs->data = data;
    fs->len = len;
    for (i = 0; i < n; i++) {
        const uint8_t *e = data + FONT_HEADER + i * FACE_SIZE;
        face_t f;
        uint8_t role = e[0];
        uint32_t roff, goff, boff;
        memset(&f, 0, sizeof f);
        if (role >= ALX_FONT_ROLE_COUNT) continue; /* unknown role: ignore */
        f.size = e[1];
        f.bpp = e[2];
        f.ascent = (int16_t)alx_rd16(e + 4);
        f.descent = (int16_t)alx_rd16(e + 6);
        f.line_height = (int16_t)alx_rd16(e + 8);
        f.range_count = alx_rd32(e + 12);
        roff = alx_rd32(e + 16);
        f.glyph_count = alx_rd32(e + 20);
        goff = alx_rd32(e + 24);
        boff = alx_rd32(e + 28);
        f.bitmap_len = alx_rd32(e + 32);
        if (f.bpp != 4 || (uint64_t)roff + (uint64_t)f.range_count * RANGE_SIZE > len ||
            (uint64_t)goff + (uint64_t)f.glyph_count * GLYPH_SIZE > len || (uint64_t)boff + f.bitmap_len > len)
            goto corrupt;
        f.ranges = data + roff;
        f.glyphs = data + goff;
        f.bitmap = data + boff;
        for (j = 0; j < f.range_count; j++) {
            const uint8_t *r = f.ranges + j * RANGE_SIZE;
            if ((uint64_t)alx_rd32(r + 8) + alx_rd16(r + 4) > f.glyph_count) goto corrupt;
        }
        for (j = 0; j < f.glyph_count; j++) {
            const uint8_t *g = f.glyphs + j * GLYPH_SIZE;
            uint32_t need = (uint32_t)((g[4] + 1) / 2) * g[5];
            if ((uint64_t)alx_rd32(g) + need > f.bitmap_len) goto corrupt;
        }
        f.present = 1;
        fs->faces[role] = f;
    }
    if (!fs->faces[ALX_FONT_BODY].present) goto corrupt;
    *out = fs;
    return ALX_OK;
corrupt:
    ALX_FREE(fs);
    return ALX_E_CORRUPT;
}

alx_status alx_fontset_load_file(alx_fontset **out, const char *path) {
    FILE *f = fopen(path, "rb");
    long n;
    uint8_t *buf;
    alx_status st;
    *out = NULL;
    if (!f) return ALX_E_IO;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return ALX_E_IO;
    }
    buf = (uint8_t *)ALX_MALLOC((size_t)n);
    if (!buf) {
        fclose(f);
        return ALX_E_NOMEM;
    }
    if (fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        ALX_FREE(buf);
        return ALX_E_IO;
    }
    fclose(f);
    st = alx_fontset_open(out, buf, (size_t)n);
    if (st) {
        ALX_FREE(buf);
        return st;
    }
    (*out)->owned = buf;
    return ALX_OK;
}

void alx_fontset_free(alx_fontset *fs) {
    if (!fs) return;
    ALX_FREE(fs->owned);
    ALX_FREE(fs);
}

void alx_font_metrics_get(const alx_fontset *fs, alx_font_role role, alx_font_metrics *m) {
    const face_t *f = role_face(fs, (int)role);
    m->size = f->size;
    m->ascent = f->ascent;
    m->descent = f->descent;
    m->line_height = f->line_height;
}

int alx_text_width(const alx_fontset *fs, alx_font_role role, const char *text, size_t len) {
    const char *p = text, *end = text + len;
    int w = 0;
    while (p < end) {
        glyph_ref r = find_glyph(fs, (int)role, alx_utf8_next(&p, end));
        if (r.g) w += r.g[8];
    }
    return w;
}

size_t alx_text_fit(const alx_fontset *fs, alx_font_role role, const char *text, size_t len, int max_width) {
    const char *p = text, *end = text + len;
    int w = 0;
    while (p < end) {
        const char *before = p;
        glyph_ref r = find_glyph(fs, (int)role, alx_utf8_next(&p, end));
        int adv = r.g ? r.g[8] : 0;
        if (w + adv > max_width && before > text) return (size_t)(before - text);
        w += adv;
    }
    return len;
}

int alx_draw_text(alx_fb *fb, const alx_fontset *fs, alx_font_role role, int x, int y, const char *text,
                  size_t len, uint8_t fg, uint8_t bg) {
    const char *p = text, *end = text + len;
    const uint8_t *lut = alx_fb_blend_lut(fb, fg, bg);
    int minx = fb->width, miny = fb->height, maxx = 0, maxy = 0;
    while (p < end) {
        glyph_ref r = find_glyph(fs, (int)role, alx_utf8_next(&p, end));
        const uint8_t *g = r.g;
        int w, h, gx, gy, row, col, stride;
        const uint8_t *bits;
        if (!g) continue;
        w = g[4];
        h = g[5];
        gx = x + (int8_t)g[6];
        gy = y + (int8_t)g[7];
        stride = (w + 1) / 2;
        bits = r.face->bitmap + alx_rd32(g);
        for (row = 0; row < h; row++) {
            int py = gy + row;
            uint8_t *dst;
            if (py < 0 || py >= fb->height) continue;
            dst = fb->pixels + (size_t)py * fb->width;
            for (col = 0; col < w; col++) {
                int px = gx + col;
                uint8_t b = bits[row * stride + col / 2];
                uint8_t cov = (col & 1) ? (b & 15) : (uint8_t)(b >> 4);
                if (!cov || px < 0 || px >= fb->width) continue;
                dst[px] = lut[cov];
            }
        }
        if (w && h) {
            if (gx < minx) minx = gx;
            if (gy < miny) miny = gy;
            if (gx + w > maxx) maxx = gx + w;
            if (gy + h > maxy) maxy = gy + h;
        }
        x += g[8];
    }
    if (maxx > minx && maxy > miny) {
        if (minx < 0) minx = 0;
        if (miny < 0) miny = 0;
        if (maxx > fb->width) maxx = fb->width;
        if (maxy > fb->height) maxy = fb->height;
        if (minx < fb->dirty_x0) fb->dirty_x0 = (int16_t)minx;
        if (miny < fb->dirty_y0) fb->dirty_y0 = (int16_t)miny;
        if (maxx > fb->dirty_x1) fb->dirty_x1 = (int16_t)maxx;
        if (maxy > fb->dirty_y1) fb->dirty_y1 = (int16_t)maxy;
    }
    return x;
}
