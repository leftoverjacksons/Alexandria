/* Article layout: token stream -> lines of styled runs; and drawing.
 * SPDX-License-Identifier: MIT */
#include "alx/layout.h"
#include "alx_internal.h"

#include <string.h>

#define MAX_DEPTH 16

typedef struct {
    alx_layout *lay;
    const alx_fontset *fs;
    const alx_layout_params *pp;
    alx_status err;

    /* block */
    uint8_t btype, bparam;
    int base_bold, base_italic, heading; /* heading: 0, 2..6 */
    uint8_t base_color;
    int16_t indent_first, indent_cont;
    int cells, cell_index, header_row;
    uint32_t block_first_line;

    /* inline style */
    int bold, italic, sup, sub;
    uint32_t link; /* index + 1 */

    /* line */
    int open;           /* a line is being built */
    uint32_t line_first_run;
    int16_t line_x0;    /* left edge for this line */
    int32_t pen;
    int has_content;
    int pending_space;
    uint8_t line_flags, line_level;

    /* start of the current space-delimited word (for moving glued words) */
    uint32_t word_run;
    uint32_t word_byte; /* byte offset within that run where the word starts */
    int32_t word_x;
    int word_valid;

    int32_t y;
    uint8_t prev_btype;
    int prev_depth;
    uint32_t counters[MAX_DEPTH + 1];
} ctx_t;

static int grow(void **p, uint32_t *cap, uint32_t need, size_t elem) {
    uint32_t nc;
    void *np;
    if (need <= *cap) return 1;
    nc = *cap ? *cap : 64;
    while (nc < need) nc *= 2;
    np = ALX_REALLOC(*p, (size_t)nc * elem);
    if (!np) return 0;
    *p = np;
    *cap = nc;
    return 1;
}

void alx_layout_init(alx_layout *lay) { memset(lay, 0, sizeof *lay); }

void alx_layout_free(alx_layout *lay) {
    ALX_FREE(lay->lines);
    ALX_FREE(lay->runs);
    ALX_FREE(lay->links);
    ALX_FREE(lay->lit);
    memset(lay, 0, sizeof *lay);
}

const char *alx_run_text(const alx_layout *lay, const alx_run *r) {
    return (r->flags & ALX_RUN_LITERAL) ? lay->lit + r->src : (const char *)lay->body + r->src;
}

static uint32_t add_literal(ctx_t *c, const char *s, size_t n) {
    alx_layout *l = c->lay;
    uint32_t off = l->lit_len;
    if (!grow((void **)&l->lit, &l->lit_cap, l->lit_len + (uint32_t)n + 1, 1)) {
        c->err = ALX_E_NOMEM;
        return 0;
    }
    memcpy(l->lit + off, s, n);
    l->lit_len += (uint32_t)n;
    l->lit[l->lit_len] = '\0';
    return off;
}

static uint8_t cur_font(const ctx_t *c) {
    int b = c->bold || c->base_bold, i = c->italic || c->base_italic;
    if (c->heading == 1) return ALX_FONT_TITLE;
    if (c->heading == 2) return ALX_FONT_H2;
    if (c->heading >= 3) return ALX_FONT_H3;
    if (c->sup || c->sub) return b ? ALX_FONT_SMALL_BOLD : ALX_FONT_SMALL;
    if (b && i) return ALX_FONT_BOLD_ITALIC;
    if (b) return ALX_FONT_BOLD;
    if (i) return ALX_FONT_ITALIC;
    return ALX_FONT_BODY;
}

static uint8_t base_font(const ctx_t *c) {
    if (c->heading == 1) return ALX_FONT_TITLE;
    if (c->heading == 2) return ALX_FONT_H2;
    if (c->heading >= 3) return ALX_FONT_H3;
    if (c->base_bold && c->base_italic) return ALX_FONT_BOLD_ITALIC;
    if (c->base_bold) return ALX_FONT_BOLD;
    if (c->base_italic) return ALX_FONT_ITALIC;
    return ALX_FONT_BODY;
}

static int8_t cur_dy(const ctx_t *c) {
    alx_font_metrics m;
    if (!c->sup && !c->sub) return 0;
    alx_font_metrics_get(c->fs, ALX_FONT_BODY, &m);
    return (int8_t)(c->sup ? -(m.ascent * 2) / 5 : m.descent / 2);
}

static void start_line(ctx_t *c) {
    c->open = 1;
    c->line_first_run = c->lay->n_runs;
    c->line_x0 = (c->lay->n_lines > c->block_first_line) ? c->indent_cont : c->indent_first;
    c->pen = c->line_x0;
    c->has_content = 0;
    c->pending_space = 0;
    c->line_flags = 0;
    c->line_level = 0;
    c->word_valid = 0;
    if (c->heading && c->lay->n_lines == c->block_first_line) {
        c->line_flags = ALX_LINE_HEADING;
        c->line_level = (uint8_t)c->heading;
    }
}

/* Close the current line (even if empty). */
static void end_line(ctx_t *c) {
    alx_layout *l = c->lay;
    alx_line *ln;
    alx_font_metrics m;
    int32_t asc, desc, lh, extra, i;
    if (!c->open) return;
    if (!grow((void **)&l->lines, &l->cap_lines, l->n_lines + 1, sizeof *l->lines)) {
        c->err = ALX_E_NOMEM;
        return;
    }
    alx_font_metrics_get(c->fs, (alx_font_role)base_font(c), &m);
    asc = m.ascent;
    desc = m.descent;
    lh = m.line_height;
    for (i = (int32_t)c->line_first_run; i < (int32_t)l->n_runs; i++) {
        const alx_run *r = &l->runs[i];
        alx_font_metrics rm;
        alx_font_metrics_get(c->fs, (alx_font_role)r->font, &rm);
        if (rm.ascent - r->dy > asc) asc = rm.ascent - r->dy;
        if (rm.descent + r->dy > desc) desc = rm.descent + r->dy;
        if (r->font != ALX_FONT_SMALL && r->font != ALX_FONT_SMALL_BOLD && rm.line_height > lh)
            lh = rm.line_height;
    }
    extra = lh - (asc + desc);
    if (extra < 0) extra = 0;
    ln = &l->lines[l->n_lines++];
    ln->y = c->y;
    ln->height = (uint16_t)(asc + desc + extra);
    ln->baseline = (uint16_t)(asc + extra / 2);
    ln->first_run = c->line_first_run;
    ln->n_runs = (uint16_t)(l->n_runs - c->line_first_run);
    ln->flags = c->line_flags;
    ln->heading_level = c->line_level;
    c->y += ln->height;
    c->open = 0;
}

static alx_run *new_run(ctx_t *c) {
    alx_layout *l = c->lay;
    alx_run *r;
    if (!grow((void **)&l->runs, &l->cap_runs, l->n_runs + 1, sizeof *l->runs)) {
        c->err = ALX_E_NOMEM;
        return NULL;
    }
    r = &l->runs[l->n_runs++];
    memset(r, 0, sizeof *r);
    return r;
}

/* Move the runs of the current word (from word_run/word_byte) onto a new
 * line. Returns 1 if anything was moved. */
static int move_word_to_next_line(ctx_t *c) {
    alx_layout *l = c->lay;
    uint32_t i, first;
    int32_t shift;
    if (!c->word_valid || c->word_x <= c->line_x0) return 0;
    first = c->word_run;
    if (c->word_byte > 0) {
        /* Split the run at the word start. */
        alx_run *r, *t;
        const char *txt;
        uint32_t k = c->word_byte;
        if (!new_run(c)) return 0;
        memmove(&l->runs[first + 2], &l->runs[first + 1], (l->n_runs - first - 2) * sizeof *l->runs);
        r = &l->runs[first];
        t = &l->runs[first + 1];
        *t = *r;
        txt = alx_run_text(l, r);
        t->src = r->src + k;
        t->len = (uint16_t)(r->len - k);
        t->x = (int16_t)c->word_x;
        t->width = (uint16_t)alx_text_width(c->fs, (alx_font_role)t->font, txt + k, t->len);
        r->len = (uint16_t)(k > 0 && txt[k - 1] == ' ' ? k - 1 : k);
        r->width = (uint16_t)alx_text_width(c->fs, (alx_font_role)r->font, txt, r->len);
        first++;
    }
    /* Close the line before the moved runs. */
    {
        uint32_t n_total = l->n_runs;
        l->n_runs = first;
        end_line(c);
        l->n_runs = n_total;
    }
    if (c->err) return 0;
    start_line(c);
    c->line_first_run = first;
    shift = c->word_x - c->line_x0;
    for (i = first; i < l->n_runs; i++) l->runs[i].x = (int16_t)(l->runs[i].x - shift);
    c->pen = c->line_x0;
    for (i = first; i < l->n_runs; i++)
        if (l->runs[i].x + l->runs[i].width > c->pen) c->pen = l->runs[i].x + l->runs[i].width;
    c->has_content = 1;
    c->word_run = first;
    c->word_byte = 0;
    c->word_x = c->line_x0;
    return 1;
}

/* Append one word (no spaces) from the body or literal pool. */
static void add_word(ctx_t *c, uint32_t src, uint32_t len, int literal, uint8_t font, uint8_t color,
                     uint8_t flags, int8_t dy, uint32_t link) {
    alx_layout *l = c->lay;
    const char *txt = literal ? l->lit + src : (const char *)l->body + src;
    int32_t w, sw = 0, maxw = c->pp->width;
    int space = c->pending_space && c->has_content;
    alx_run *r;
    if (c->err || len == 0) return;
    if (!c->open) start_line(c);
    w = alx_text_width(c->fs, (alx_font_role)font, txt, len);
    if (space) sw = alx_text_width(c->fs, (alx_font_role)font, " ", 1);

    if (c->has_content && c->pen + sw + w > maxw) {
        if (!space && move_word_to_next_line(c)) {
            /* glued continuation: the whole word moved down */
        } else {
            end_line(c);
            if (c->err) return;
            start_line(c);
            space = 0;
            sw = 0;
        }
    }
    /* Word wider than a whole line: break it at code point boundaries. */
    while (c->line_x0 + w > maxw && len > 0 && !c->has_content) {
        size_t fit = alx_text_fit(c->fs, (alx_font_role)font, txt, len, maxw - c->line_x0);
        r = new_run(c);
        if (!r) return;
        r->src = src;
        r->len = (uint16_t)fit;
        r->x = (int16_t)c->pen;
        r->width = (uint16_t)alx_text_width(c->fs, (alx_font_role)font, txt, fit);
        r->font = font;
        r->color = color;
        r->flags = (uint8_t)(flags | (literal ? ALX_RUN_LITERAL : 0));
        r->dy = dy;
        r->link = link;
        c->has_content = 1;
        end_line(c);
        if (c->err) return;
        start_line(c);
        src += (uint32_t)fit;
        txt += fit;
        len -= (uint32_t)fit;
        w = alx_text_width(c->fs, (alx_font_role)font, txt, len);
        space = 0;
        sw = 0;
    }
    if (len == 0) return;

    if (space || !c->has_content) {
        /* A new space-delimited word starts here. */
        c->word_valid = 1;
        c->word_x = c->pen + sw;
        c->word_run = l->n_runs;
        c->word_byte = 0;
    }
    if (l->n_runs > c->line_first_run) {
        alx_run *last = &l->runs[l->n_runs - 1];
        if (!literal && !(last->flags & ALX_RUN_LITERAL) && last->font == font && last->color == color &&
            last->flags == flags && last->dy == dy && last->link == link &&
            last->src + last->len + (space ? 1u : 0u) == src && last->len + len + 1 < 0xFFFF) {
            if (space) {
                c->word_run = l->n_runs - 1;
                c->word_byte = last->len + 1;
            }
            last->len = (uint16_t)(src + len - last->src);
            last->width = (uint16_t)(last->width + sw + w);
            c->pen += sw + w;
            c->has_content = 1;
            c->pending_space = 0;
            return;
        }
    }
    r = new_run(c);
    if (!r) return;
    r->src = src;
    r->len = (uint16_t)len;
    r->x = (int16_t)(c->pen + sw);
    r->width = (uint16_t)w;
    r->font = font;
    r->color = color;
    r->flags = (uint8_t)(flags | (literal ? ALX_RUN_LITERAL : 0));
    r->dy = dy;
    r->link = link;
    c->pen += sw + w;
    c->has_content = 1;
    c->pending_space = 0;
}

static uint8_t cur_color(const ctx_t *c) { return c->link ? (uint8_t)ALX_COL_LINK : c->base_color; }
static uint8_t cur_flags(const ctx_t *c) { return c->link ? (uint8_t)ALX_RUN_UNDERLINE : 0; }

static void add_text(ctx_t *c, uint32_t src, uint32_t len) {
    const uint8_t *t = c->lay->body;
    uint32_t i = src, end = src + len;
    while (i < end && !c->err) {
        uint32_t j;
        if (t[i] == ' ') {
            c->pending_space = 1;
            i++;
            continue;
        }
        j = i;
        while (j < end && t[j] != ' ') j++;
        add_word(c, i, j - i, 0, cur_font(c), cur_color(c), cur_flags(c), cur_dy(c), c->link);
        i = j;
    }
}

static void add_literal_word(ctx_t *c, const char *s, uint8_t font, uint8_t color) {
    size_t n = strlen(s);
    uint32_t off = add_literal(c, s, n);
    if (c->err) return;
    add_word(c, off, (uint32_t)n, 1, font, color, 0, 0, 0);
}

static void finish_block(ctx_t *c) {
    alx_layout *l = c->lay;
    if (c->open) {
        if (c->has_content) end_line(c);
        else c->open = 0;
    }
    if (c->err || l->n_lines <= c->block_first_line) return;
    if (c->heading == 1 || c->heading == 2 || (c->btype == ALX_BLOCK_TABLE_ROW && c->cells >= 2)) {
        l->lines[l->n_lines - 1].flags |= ALX_LINE_RULE_BELOW;
        c->y += c->heading ? 6 : 3;
    }
}

static int count_cells(const uint8_t *b, uint32_t pos, uint32_t size) {
    alx_tok_iter it;
    alx_token t;
    int cells = 1;
    alx_tok_init(&it, b, size);
    it.pos = pos;
    while (alx_tok_next(&it, &t) != ALX_TOK_END) {
        if (t.type == ALX_TOK_BLOCK || t.type == ALX_TOK_ERROR) break;
        if (t.type == ALX_TOK_CELL) cells++;
    }
    return cells;
}

static void begin_block(ctx_t *c, uint8_t type, uint8_t param, uint32_t next_pos, uint32_t size) {
    int16_t ind = (int16_t)c->pp->indent;
    int32_t gap = c->pp->para_spacing;
    int depth = 0;
    finish_block(c);
    c->btype = type;
    c->bparam = param;
    c->base_bold = c->base_italic = 0;
    c->heading = 0;
    c->base_color = ALX_COL_INK;
    c->indent_first = c->indent_cont = 0;
    c->cells = 0;
    c->cell_index = 0;
    c->header_row = 0;
    c->bold = c->italic = c->sup = c->sub = 0;
    c->link = 0;

    switch (type) {
    case ALX_BLOCK_HEADING:
        c->heading = param < 2 ? 2 : param;
        c->base_color = ALX_COL_HEADING;
        gap = c->heading == 2 ? gap * 2 : (gap * 3) / 2;
        break;
    case ALX_BLOCK_LIST_ITEM:
        depth = param & 0x7F;
        if (depth < 1) depth = 1;
        if (depth > MAX_DEPTH) depth = MAX_DEPTH;
        c->indent_first = c->indent_cont = (int16_t)(ind * depth);
        if (c->prev_btype == ALX_BLOCK_LIST_ITEM) gap /= 3;
        break;
    case ALX_BLOCK_TABLE_ROW:
        c->cells = count_cells(c->lay->body, next_pos, size);
        c->header_row = param & 1;
        c->base_bold = c->header_row;
        if (c->prev_btype == ALX_BLOCK_TABLE_ROW || c->prev_btype == ALX_BLOCK_CAPTION) gap = 2;
        break;
    case ALX_BLOCK_QUOTE:
        c->indent_first = c->indent_cont = ind;
        c->base_italic = 1;
        break;
    case ALX_BLOCK_NOTE:
        c->indent_first = c->indent_cont = (int16_t)(ind / 2);
        c->base_italic = 1;
        c->base_color = ALX_COL_MUTED;
        break;
    case ALX_BLOCK_CAPTION:
        c->base_italic = 1;
        c->base_color = ALX_COL_MUTED;
        break;
    case ALX_BLOCK_DEF_TERM:
        c->base_bold = 1;
        break;
    case ALX_BLOCK_DEF_DESC:
        c->indent_first = c->indent_cont = ind;
        if (c->prev_btype == ALX_BLOCK_DEF_TERM) gap = 0;
        break;
    default:
        break;
    }
    if (c->lay->n_lines > 0) c->y += gap;
    c->block_first_line = c->lay->n_lines;

    /* List numbering. */
    if (type == ALX_BLOCK_LIST_ITEM) {
        int d;
        char marker[16];
        int ordered = (param & 0x80) != 0;
        if (c->prev_btype == ALX_BLOCK_LIST_ITEM && c->prev_depth >= depth) c->counters[depth]++;
        else c->counters[depth] = 1;
        for (d = depth + 1; d <= MAX_DEPTH; d++) c->counters[d] = 0;
        c->prev_depth = depth;
        if (ordered) {
            /* "%u." without stdio */
            uint32_t v = c->counters[depth];
            char tmp[12];
            int n = 0, k = 0;
            do { tmp[n++] = (char)('0' + v % 10); v /= 10; } while (v && n < 10);
            while (n) marker[k++] = tmp[--n];
            marker[k++] = '.';
            marker[k] = '\0';
        } else {
            memcpy(marker, depth == 1 ? "\xE2\x80\xA2" : (depth == 2 ? "\xE2\x97\xA6" : "\xE2\x80\x93"), 4);
        }
        {
            /* Marker right-aligned in the gutter before the item text. */
            size_t n = strlen(marker);
            uint32_t off = add_literal(c, marker, n);
            int w = alx_text_width(c->fs, ALX_FONT_BODY, marker, n);
            alx_run *r;
            if (c->err) return;
            start_line(c);
            r = new_run(c);
            if (!r) return;
            r->src = off;
            r->len = (uint16_t)n;
            r->width = (uint16_t)w;
            r->x = (int16_t)(c->indent_first - w - c->pp->indent / 4);
            if (r->x < 0) r->x = 0;
            r->font = ALX_FONT_BODY;
            r->color = ALX_COL_MUTED;
            r->flags = ALX_RUN_LITERAL;
        }
    } else {
        c->prev_depth = 0;
    }
    c->prev_btype = type;
}

alx_status alx_layout_article(alx_layout *lay, const alx_fontset *fs, const alx_layout_params *pp,
                              const char *title, const uint8_t *body, uint32_t size) {
    ctx_t c;
    alx_tok_iter it;
    alx_token t;
    uint32_t i;

    lay->n_lines = lay->n_runs = lay->n_links = lay->lit_len = 0;
    lay->height = 0;
    lay->width = pp->width;
    lay->body = body;
    memset(&c, 0, sizeof c);
    c.lay = lay;
    c.fs = fs;
    c.pp = pp;
    c.base_color = ALX_COL_INK;

    if (title && *title) {
        size_t n = strlen(title);
        uint32_t off = add_literal(&c, title, n), k = 0;
        c.heading = 1;
        c.base_color = ALX_COL_HEADING;
        c.block_first_line = 0;
        /* Title words, wrapped. */
        while (k < n && !c.err) {
            uint32_t j = k;
            if (title[k] == ' ') { c.pending_space = 1; k++; continue; }
            while (j < n && title[j] != ' ') j++;
            add_word(&c, off + k, j - k, 1, ALX_FONT_TITLE, ALX_COL_HEADING, 0, 0, 0);
            k = j;
        }
        c.btype = ALX_BLOCK_HEADING;
        finish_block(&c);
        c.heading = 0;
        c.prev_btype = ALX_BLOCK_HEADING;
    }

    alx_tok_init(&it, body, size);
    while (!c.err && alx_tok_next(&it, &t) != ALX_TOK_END) {
        switch (t.type) {
        case ALX_TOK_BLOCK:
            begin_block(&c, t.block_type, t.block_param, it.pos, size);
            break;
        case ALX_TOK_TEXT:
            if (c.btype == 0) begin_block(&c, ALX_BLOCK_PARAGRAPH, 0, it.pos, size);
            add_text(&c, (uint32_t)(t.data - body), t.len);
            break;
        case ALX_TOK_BOLD_ON: c.bold = 1; break;
        case ALX_TOK_BOLD_OFF: c.bold = 0; break;
        case ALX_TOK_ITALIC_ON: c.italic = 1; break;
        case ALX_TOK_ITALIC_OFF: c.italic = 0; break;
        case ALX_TOK_SUP_ON: c.sup = 1; break;
        case ALX_TOK_SUP_OFF: c.sup = 0; break;
        case ALX_TOK_SUB_ON: c.sub = 1; break;
        case ALX_TOK_SUB_OFF: c.sub = 0; break;
        case ALX_TOK_LINK_START:
            if (!grow((void **)&lay->links, &lay->cap_links, lay->n_links + 1, sizeof *lay->links)) {
                c.err = ALX_E_NOMEM;
                break;
            }
            lay->links[lay->n_links].article = t.link_target;
            lay->links[lay->n_links].first_line = 0xFFFFFFFFu;
            lay->links[lay->n_links].last_line = 0;
            c.link = ++lay->n_links;
            break;
        case ALX_TOK_LINK_END: c.link = 0; break;
        case ALX_TOK_CELL:
            c.cell_index++;
            if (c.cells == 2 && !c.header_row) {
                /* key: value */
                c.base_bold = 0;
                c.pending_space = 1;
            } else {
                c.pending_space = 1;
                add_literal_word(&c, "\xE2\x94\x82", ALX_FONT_BODY, ALX_COL_RULE); /* │ */
                c.pending_space = 1;
            }
            break;
        case ALX_TOK_LINE_BREAK:
            if (c.open) {
                end_line(&c);
                start_line(&c);
            }
            break;
        case ALX_TOK_ERROR:
            c.err = ALX_E_CORRUPT;
            break;
        default:
            break;
        }
        /* Key cell of a two-cell row is bold. */
        if (t.type == ALX_TOK_BLOCK && c.btype == ALX_BLOCK_TABLE_ROW && c.cells == 2 && !c.header_row)
            c.base_bold = 1;
    }
    finish_block(&c);
    lay->height = c.y;

    /* Link line ranges. */
    for (i = 0; i < lay->n_lines; i++) {
        const alx_line *ln = &lay->lines[i];
        uint32_t k;
        for (k = ln->first_run; k < ln->first_run + ln->n_runs; k++) {
            uint32_t li = lay->runs[k].link;
            if (!li) continue;
            if (lay->links[li - 1].first_line == 0xFFFFFFFFu) lay->links[li - 1].first_line = i;
            lay->links[li - 1].last_line = i;
        }
    }
    return c.err;
}

uint32_t alx_layout_line_at(const alx_layout *lay, int32_t y) {
    uint32_t lo = 0, hi = lay->n_lines;
    while (lo < hi) {
        uint32_t mid = (lo + hi) / 2;
        if (lay->lines[mid].y + lay->lines[mid].height <= y) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

uint32_t alx_layout_page_end(const alx_layout *lay, uint32_t first, int32_t height) {
    uint32_t i;
    int32_t top;
    if (first >= lay->n_lines) return lay->n_lines;
    top = lay->lines[first].y;
    for (i = first; i < lay->n_lines; i++)
        if (lay->lines[i].y + lay->lines[i].height - top > height) break;
    return i > first ? i : first + 1;
}

void alx_layout_draw(const alx_layout *lay, alx_fb *fb, const alx_fontset *fs, const alx_theme *th, int x0,
                     int y0, uint32_t first, uint32_t end, int32_t selected) {
    uint32_t i, k;
    int32_t top;
    if (first >= lay->n_lines) return;
    if (end > lay->n_lines) end = lay->n_lines;
    top = lay->lines[first].y;
    for (i = first; i < end; i++) {
        const alx_line *ln = &lay->lines[i];
        int y = y0 + (int)(ln->y - top);
        int base = y + ln->baseline;
        for (k = ln->first_run; k < ln->first_run + ln->n_runs; k++) {
            const alx_run *r = &lay->runs[k];
            int sel = selected >= 0 && r->link == (uint32_t)selected + 1;
            uint8_t fg = th->c[r->color], bg = th->c[ALX_COL_PAPER];
            if (sel) {
                fg = th->c[ALX_COL_SELECT_FG];
                bg = th->c[ALX_COL_SELECT_BG];
                alx_fb_fill_rect(fb, x0 + r->x - 2, y, r->width + 4, ln->height, bg);
            }
            alx_draw_text(fb, fs, (alx_font_role)r->font, x0 + r->x, base + r->dy, alx_run_text(lay, r), r->len,
                          fg, bg);
            if ((r->flags & ALX_RUN_UNDERLINE) && !sel) alx_fb_hline(fb, x0 + r->x, base + 2, r->width, fg);
        }
        if (ln->flags & ALX_LINE_RULE_BELOW)
            alx_fb_hline(fb, x0, y + ln->height + 1, lay->width, th->c[ALX_COL_RULE]);
    }
}
