/*
 * Alexandria core - article layout and rendering.
 *
 * alx_layout_article() turns an article's token stream into lines of styled
 * runs for a given content width and font set. The layout references the
 * article body (it does not copy text), so the body must stay valid while the
 * layout is used. Run text is either a slice of the body or of a small
 * literal pool (bullets, list numbers, separators, the title).
 *
 * Memory is proportional to the article: roughly 16 bytes per run plus 16 per
 * line (about 60 KB for a 50 KB article).
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ALX_LAYOUT_H
#define ALX_LAYOUT_H

#include "alx/gfx.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Semantic colours; a theme maps them to palette indices. */
typedef enum {
    ALX_COL_PAPER = 0,
    ALX_COL_INK,
    ALX_COL_MUTED,     /* notes, captions, status text */
    ALX_COL_LINK,
    ALX_COL_HEADING,
    ALX_COL_RULE,      /* separators */
    ALX_COL_ACCENT,    /* warnings, emphasis in UI */
    ALX_COL_SELECT_BG, /* selected link / menu item */
    ALX_COL_SELECT_FG,
    ALX_COL_COUNT
} alx_color_role;

typedef struct {
    uint8_t c[ALX_COL_COUNT]; /* palette index per role */
} alx_theme;

enum {
    ALX_RUN_LITERAL = 1,   /* text is in the literal pool, not the body */
    ALX_RUN_UNDERLINE = 2
};

typedef struct {
    uint32_t src;     /* byte offset in the body or literal pool */
    uint32_t link;    /* index into links + 1; 0 = not a link */
    int16_t x;        /* from the content left edge */
    uint16_t width;
    uint16_t len;     /* bytes */
    int8_t dy;        /* baseline shift (superscript/subscript) */
    uint8_t font;     /* alx_font_role */
    uint8_t color;    /* alx_color_role */
    uint8_t flags;
} alx_run;

enum {
    ALX_LINE_RULE_BELOW = 1, /* draw a separator under the line */
    ALX_LINE_HEADING = 2     /* first line of a heading (for contents) */
};

typedef struct {
    int32_t y;          /* top, from the start of the article */
    uint16_t height;
    uint16_t baseline;  /* from the line top */
    uint32_t first_run;
    uint16_t n_runs;
    uint8_t flags;
    uint8_t heading_level; /* for ALX_LINE_HEADING lines */
} alx_line;

typedef struct {
    uint32_t article;   /* target article ID */
    uint32_t first_line, last_line;
} alx_link;

typedef struct {
    uint16_t width;          /* content width in pixels */
    uint16_t para_spacing;   /* extra space between blocks */
    uint16_t indent;         /* per list level / quote */
} alx_layout_params;

typedef struct {
    alx_line *lines;
    uint32_t n_lines, cap_lines;
    alx_run *runs;
    uint32_t n_runs, cap_runs;
    alx_link *links;
    uint32_t n_links, cap_links;
    char *lit;
    uint32_t lit_len, lit_cap;
    int32_t height;          /* total height in pixels */
    uint16_t width;          /* content width used */
    const uint8_t *body;
} alx_layout;

void alx_layout_init(alx_layout *lay);
void alx_layout_free(alx_layout *lay);
/* Lay out an article. title may be NULL. Reuses the layout's buffers. */
alx_status alx_layout_article(alx_layout *lay, const alx_fontset *fs, const alx_layout_params *params,
                              const char *title, const uint8_t *body, uint32_t size);

/* Text of a run. */
const char *alx_run_text(const alx_layout *lay, const alx_run *run);

/* Index of the first line whose bottom is below y (n_lines if none). */
uint32_t alx_layout_line_at(const alx_layout *lay, int32_t y);
/* Lines [first, return) fit entirely within `height` pixels starting at
 * line `first`; always at least one line if first < n_lines. */
uint32_t alx_layout_page_end(const alx_layout *lay, uint32_t first, int32_t height);

/* Draw lines [first, end) with line `first` at screen y = y0 and the content
 * left edge at x0. Links with index `selected_link` (0-based; -1 = none) are
 * drawn highlighted. */
void alx_layout_draw(const alx_layout *lay, alx_fb *fb, const alx_fontset *fs, const alx_theme *theme,
                     int x0, int y0, uint32_t first, uint32_t end, int32_t selected_link);

#ifdef __cplusplus
}
#endif

#endif /* ALX_LAYOUT_H */
