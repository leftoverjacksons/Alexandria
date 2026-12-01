/* Reader UI state machine and screens (DESIGN.md §9).
 * SPDX-License-Identifier: MIT */
#include "alx/ui.h"
#include "alx_internal.h"

#include <stdio.h>
#include <string.h>

#define MAX_RESULTS 60
#define MAX_BACK 32
#define MAX_VISITED 50
#define QUERY_CAP 64

typedef enum { SCR_HOME, SCR_SEARCH, SCR_ARTICLE, SCR_MENU, SCR_LIST } screen_t;
typedef enum { LIST_CONTENTS, LIST_HISTORY } list_t;
typedef enum { BK_ARTICLE, BK_SEARCH, BK_HOME } back_kind;

/* Search wheel: a-z, 0-9, space, delete, go to results. */
static const char *const WHEEL[] = {
    "a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l", "m", "n", "o", "p", "q", "r",
    "s", "t", "u", "v", "w", "x", "y", "z", "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    "_", "\xE2\x8C\xAB" /* ⌫ */, "\xE2\x9C\x93" /* ✓ */};
#define WHEEL_N ((int)(sizeof WHEEL / sizeof WHEEL[0]))
#define WHEEL_SPACE 36
#define WHEEL_DEL 37
#define WHEEL_GO 38

typedef enum { MI_CONTENTS, MI_SEARCH, MI_RANDOM, MI_HISTORY, MI_HOME, MI_MAIN, MI_ABOUT } menu_item;
static const char *const MENU_LABEL[] = {"Contents", "Search", "Random article", "History",
                                         "Home", "Main page", "About this pack"};

typedef struct {
    back_kind kind;
    uint32_t id;
    uint32_t top;
} back_entry;

struct alx_ui {
    alx_ui_config cfg;
    int margin, status_h, header_h;
    screen_t screen;

    /* lists shared by home and menu */
    menu_item items[8];
    int n_items, sel;

    /* search */
    char query[QUERY_CAP];
    int qlen, wheel, in_results, res_sel;
    alx_search_hit results[MAX_RESULTS];
    int n_results;

    /* article (id ALX_NO_ARTICLE = the About page) */
    uint32_t article;
    char title[ALX_TITLE_MAX + 1];
    alx_layout lay;
    uint32_t *pages;
    uint32_t n_pages, cap_pages;
    uint32_t top;      /* first visible line */
    int32_t link;      /* selected link index, -1 = read mode */
    uint8_t *about;    /* About page body */
    uint32_t about_len;

    /* list screen (contents / history) */
    list_t list_kind;
    screen_t list_return;
    uint32_t *list_lines; /* contents: line indices */
    uint32_t list_n, list_cap;
    int list_sel;

    screen_t menu_return;
    back_entry back[MAX_BACK];
    int n_back;
    uint32_t visited[MAX_VISITED];
    int n_visited;
    uint32_t rng;
    char state[192];
};

/* ------------------------------------------------------------- helpers */
static uint8_t col(const alx_ui *ui, alx_color_role r) { return ui->cfg.theme->c[r]; }

static int content_h(const alx_ui *ui) { return ui->cfg.fb->height - ui->margin - ui->status_h; }
static int content_w(const alx_ui *ui) { return ui->cfg.fb->width - 2 * ui->margin; }

static int line_h(const alx_ui *ui, alx_font_role r) {
    alx_font_metrics m;
    alx_font_metrics_get(ui->cfg.fonts, r, &m);
    return m.line_height;
}

static int ascent(const alx_ui *ui, alx_font_role r) {
    alx_font_metrics m;
    alx_font_metrics_get(ui->cfg.fonts, r, &m);
    return m.ascent;
}

/* Draw text clipped to max_w with an ellipsis. Returns pen x. */
static int draw_trunc(alx_ui *ui, alx_font_role role, int x, int base, int max_w, const char *s, size_t n,
                      uint8_t fg, uint8_t bg) {
    const alx_fontset *fs = ui->cfg.fonts;
    if (alx_text_width(fs, role, s, n) > max_w) {
        static const char ell[] = "\xE2\x80\xA6";
        int ew = alx_text_width(fs, role, ell, 3);
        size_t fit = alx_text_fit(fs, role, s, n, max_w - ew);
        x = alx_draw_text(ui->cfg.fb, fs, role, x, base, s, fit, fg, bg);
        return alx_draw_text(ui->cfg.fb, fs, role, x, base, ell, 3, fg, bg);
    }
    return alx_draw_text(ui->cfg.fb, fs, role, x, base, s, n, fg, bg);
}

static void clear(alx_ui *ui) {
    alx_fb *fb = ui->cfg.fb;
    alx_fb_fill_rect(fb, 0, 0, fb->width, fb->height, col(ui, ALX_COL_PAPER));
}

static void draw_header(alx_ui *ui, const char *text) {
    int base = ui->margin + ascent(ui, ALX_FONT_H2);
    draw_trunc(ui, ALX_FONT_H2, ui->margin, base, content_w(ui), text, strlen(text), col(ui, ALX_COL_HEADING),
               col(ui, ALX_COL_PAPER));
    alx_fb_hline(ui->cfg.fb, ui->margin, ui->margin + ui->header_h - 4, content_w(ui), col(ui, ALX_COL_RULE));
}

static void draw_status(alx_ui *ui, const char *left, const char *right) {
    alx_fb *fb = ui->cfg.fb;
    int y = fb->height - ui->status_h;
    int base = y + 2 + ascent(ui, ALX_FONT_SMALL);
    int rw = right ? alx_text_width(ui->cfg.fonts, ALX_FONT_SMALL, right, strlen(right)) : 0;
    alx_fb_hline(fb, ui->margin, y, content_w(ui), col(ui, ALX_COL_RULE));
    if (left)
        draw_trunc(ui, ALX_FONT_SMALL, ui->margin, base, content_w(ui) - rw - ui->margin, left, strlen(left),
                   col(ui, ALX_COL_MUTED), col(ui, ALX_COL_PAPER));
    if (right)
        alx_draw_text(fb, ui->cfg.fonts, ALX_FONT_SMALL, fb->width - ui->margin - rw, base, right, strlen(right),
                      col(ui, ALX_COL_MUTED), col(ui, ALX_COL_PAPER));
}

/* Generic selectable list. get(i) returns the text and an indent level. */
typedef const char *(*item_fn)(alx_ui *ui, int i, char *buf, size_t cap, int *indent, int *dim);

static void draw_list(alx_ui *ui, int y0, int y1, int n, int sel, item_fn get) {
    int lh = line_h(ui, ALX_FONT_UI) + 4, rows = (y1 - y0) / lh, top = 0, i;
    char buf[ALX_TITLE_MAX * 2 + 8];
    if (rows < 1) rows = 1;
    if (sel >= rows) top = sel - rows + 1;
    if (sel >= 0 && n > rows && top < sel - rows / 2) top = sel - rows / 2;
    if (top > n - rows) top = n - rows;
    if (top < 0) top = 0;
    for (i = top; i < n && i < top + rows; i++) {
        int indent = 0, dim = 0, y = y0 + (i - top) * lh, x;
        const char *s = get(ui, i, buf, sizeof buf, &indent, &dim);
        uint8_t fg = dim ? col(ui, ALX_COL_MUTED) : col(ui, ALX_COL_INK), bg = col(ui, ALX_COL_PAPER);
        alx_font_role role = ALX_FONT_UI;
        if (i == sel) {
            fg = col(ui, ALX_COL_SELECT_FG);
            bg = col(ui, ALX_COL_SELECT_BG);
            role = ALX_FONT_UI_BOLD;
            alx_fb_fill_rect(ui->cfg.fb, ui->margin - 4, y, content_w(ui) + 8, lh, bg);
        }
        x = ui->margin + indent * (int)ui->cfg.ppi / 6;
        draw_trunc(ui, role, x, y + 2 + ascent(ui, ALX_FONT_UI), content_w(ui) - (x - ui->margin), s, strlen(s), fg,
                   bg);
    }
    if (n > rows) {
        /* scroll indicator */
        int h = y1 - y0, bh = h * rows / n, by = y0 + h * top / n;
        alx_fb_fill_rect(ui->cfg.fb, ui->cfg.fb->width - ui->margin / 2, by, 2, bh < 8 ? 8 : bh,
                         col(ui, ALX_COL_RULE));
    }
}

static uint32_t rnd(alx_ui *ui) {
    uint32_t x = ui->rng ? ui->rng : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    ui->rng = x;
    return x;
}

/* ------------------------------------------------------------ back stack */
static void push_back(alx_ui *ui, back_kind kind) {
    back_entry e;
    e.kind = kind;
    e.id = ui->article;
    e.top = ui->top;
    if (ui->n_back == MAX_BACK) {
        memmove(ui->back, ui->back + 1, (MAX_BACK - 1) * sizeof ui->back[0]);
        ui->n_back--;
    }
    ui->back[ui->n_back++] = e;
}

static void note_visited(alx_ui *ui, uint32_t id) {
    int i;
    for (i = 0; i < ui->n_visited; i++)
        if (ui->visited[i] == id) {
            memmove(ui->visited + 1, ui->visited, (size_t)i * sizeof ui->visited[0]);
            ui->visited[0] = id;
            return;
        }
    if (ui->n_visited < MAX_VISITED) ui->n_visited++;
    memmove(ui->visited + 1, ui->visited, (size_t)(ui->n_visited - 1) * sizeof ui->visited[0]);
    ui->visited[0] = id;
}

/* --------------------------------------------------------------- article */
static alx_status paginate(alx_ui *ui) {
    uint32_t first = 0;
    ui->n_pages = 0;
    while (first < ui->lay.n_lines || ui->n_pages == 0) {
        if (ui->n_pages == ui->cap_pages) {
            uint32_t nc = ui->cap_pages ? ui->cap_pages * 2 : 64;
            uint32_t *np = (uint32_t *)ALX_REALLOC(ui->pages, nc * sizeof *np);
            if (!np) return ALX_E_NOMEM;
            ui->pages = np;
            ui->cap_pages = nc;
        }
        ui->pages[ui->n_pages++] = first;
        if (first >= ui->lay.n_lines) break;
        first = alx_layout_page_end(&ui->lay, first, content_h(ui) - ui->margin);
    }
    return ALX_OK;
}

static uint32_t page_of_line(const alx_ui *ui, uint32_t line) {
    uint32_t lo = 0, hi = ui->n_pages;
    while (hi - lo > 1) {
        uint32_t mid = (lo + hi) / 2;
        if (ui->pages[mid] <= line) lo = mid;
        else hi = mid;
    }
    return lo;
}

static uint32_t view_end(const alx_ui *ui) {
    return alx_layout_page_end(&ui->lay, ui->top, content_h(ui) - ui->margin);
}

static alx_status layout_current(alx_ui *ui) {
    const uint8_t *body;
    uint32_t size;
    alx_layout_params pp;
    alx_status st;
    if (ui->article == ALX_NO_ARTICLE) {
        body = ui->about;
        size = ui->about_len;
    } else {
        st = alx_article_load(ui->cfg.pack, ui->article, &body, &size);
        if (st) return st;
    }
    pp.width = (uint16_t)content_w(ui);
    pp.para_spacing = (uint16_t)(ui->cfg.ppi / 12);
    pp.indent = (uint16_t)(ui->cfg.ppi / 4);
    st = alx_layout_article(&ui->lay, ui->cfg.fonts, &pp, ui->title, body, size);
    if (st && st != ALX_E_CORRUPT) return st; /* show what was laid out of a corrupt article */
    return paginate(ui);
}

static alx_status show_article(alx_ui *ui, uint32_t id, uint32_t top) {
    alx_status st;
    ui->article = id;
    if (id == ALX_NO_ARTICLE) snprintf(ui->title, sizeof ui->title, "About this pack");
    else {
        st = alx_article_title(ui->cfg.pack, id, ui->title, sizeof ui->title);
        if (st) return st;
    }
    st = layout_current(ui);
    if (st) return st;
    if (top >= ui->lay.n_lines) top = 0;
    ui->top = ui->cfg.scroll_lines ? top : ui->pages[page_of_line(ui, top)];
    ui->link = -1;
    ui->screen = SCR_ARTICLE;
    if (id != ALX_NO_ARTICLE) note_visited(ui, id);
    return ALX_OK;
}

alx_status alx_ui_open_article(alx_ui *ui, uint32_t id) {
    if (id >= alx_pack_article_count(ui->cfg.pack)) return ALX_E_RANGE;
    return show_article(ui, id, 0);
}

static void open_from(alx_ui *ui, uint32_t id, back_kind from) {
    push_back(ui, from);
    if (show_article(ui, id, 0) != ALX_OK) ui->n_back--; /* stay where we were */
}

static int go_back(alx_ui *ui) {
    while (ui->n_back > 0) {
        back_entry e = ui->back[--ui->n_back];
        if (e.kind == BK_SEARCH) {
            ui->screen = SCR_SEARCH;
            ui->in_results = ui->n_results > 0;
            return 1;
        }
        if (e.kind == BK_HOME) break;
        if (show_article(ui, e.id, e.top) == ALX_OK) return 1;
    }
    ui->screen = SCR_HOME;
    ui->sel = 0;
    return 1;
}

static void random_article(alx_ui *ui, back_kind from) {
    uint32_t n = alx_pack_article_count(ui->cfg.pack), i;
    for (i = 0; i < 16 && n; i++) {
        alx_article_info info;
        uint32_t id = rnd(ui) % n;
        if (alx_article_info_get(ui->cfg.pack, id, &info) == ALX_OK && info.body_size > 0) {
            open_from(ui, id, from);
            return;
        }
    }
}

/* ------------------------------------------------------------ about page */
static void about_add(alx_ui *ui, uint8_t *buf, uint32_t *n, uint32_t cap, uint8_t type, const char *a,
                      const char *b) {
    size_t la = strlen(a), lb = b ? strlen(b) : 0;
    (void)ui;
    if (*n + 3 + la + lb + 4 > cap) return;
    buf[(*n)++] = 0x01;
    buf[(*n)++] = type;
    buf[(*n)++] = (uint8_t)(type == ALX_BLOCK_HEADING ? 2 : type == ALX_BLOCK_LIST_ITEM ? 1 : 0);
    if (b) buf[(*n)++] = 0x02; /* bold label */
    memcpy(buf + *n, a, la);
    *n += (uint32_t)la;
    if (b) {
        buf[(*n)++] = 0x03;
        buf[(*n)++] = ' ';
        memcpy(buf + *n, b, lb);
        *n += (uint32_t)lb;
    }
}

static alx_status build_about(alx_ui *ui) {
    static const char *const keys[][2] = {{"title", "Title"},     {"description", "About"}, {"date", "Snapshot"},
                                          {"source", "Source"},   {"license", "Licence"},   {"language", "Language"}};
    const uint32_t cap = 8192;
    uint8_t *buf = (uint8_t *)ALX_MALLOC(cap);
    uint32_t n = 0;
    size_t i;
    char v[1024];
    if (!buf) return ALX_E_NOMEM;
    for (i = 0; i < sizeof keys / sizeof keys[0]; i++)
        if (alx_pack_meta(ui->cfg.pack, keys[i][0], v, sizeof v) == ALX_OK)
            about_add(ui, buf, &n, cap, ALX_BLOCK_PARAGRAPH, keys[i][1], v);
    snprintf(v, sizeof v, "%u articles, %u titles", alx_pack_article_count(ui->cfg.pack),
             alx_pack_title_count(ui->cfg.pack));
    about_add(ui, buf, &n, cap, ALX_BLOCK_PARAGRAPH, "Contents", v);
    if (alx_pack_meta(ui->cfg.pack, "attribution", v, sizeof v) == ALX_OK)
        about_add(ui, buf, &n, cap, ALX_BLOCK_NOTE, v, NULL);
    about_add(ui, buf, &n, cap, ALX_BLOCK_HEADING, "Medical notice", NULL);
    about_add(ui, buf, &n, cap, ALX_BLOCK_PARAGRAPH,
              "This is an encyclopedia, not a clinical reference. Text may be incomplete or out of date. "
              "Colours in pictures on this display are approximate: rely on the written descriptions.",
              NULL);
    about_add(ui, buf, &n, cap, ALX_BLOCK_HEADING, "Controls", NULL);
    about_add(ui, buf, &n, cap, ALX_BLOCK_LIST_ITEM, "Turn:", "next or previous page; move the selection.");
    about_add(ui, buf, &n, cap, ALX_BLOCK_LIST_ITEM, "Press:", "select. In an article, enters link mode.");
    about_add(ui, buf, &n, cap, ALX_BLOCK_LIST_ITEM, "Hold:", "back. In search, deletes a letter.");
    about_add(ui, buf, &n, cap, ALX_BLOCK_LIST_ITEM, "Hold longer:", "menu (contents, search, home).");
    ALX_FREE(ui->about);
    ui->about = buf;
    ui->about_len = n;
    return ALX_OK;
}

/* ---------------------------------------------------------------- search */
static void run_search(alx_ui *ui) {
    size_t n = 0, nw = 0, i;
    alx_search_hit words[MAX_RESULTS];
    ui->n_results = 0;
    ui->res_sel = 0;
    if (ui->qlen == 0) return;
    if (alx_search(ui->cfg.pack, ui->query, 0, ui->results, MAX_RESULTS, &n) != ALX_OK) n = 0;
    /* Collapse several titles for the same article into one entry at the
     * position of the first, preferring the canonical title over redirects
     * (e.g. "Tourniquet" rather than the misspelling "Tourniquent"). */
    {
        size_t k = 0, j;
        for (i = 0; i < n; i++) {
            for (j = 0; j < k; j++)
                if (ui->results[j].article_id == ui->results[i].article_id) break;
            if (j == k) ui->results[k++] = ui->results[i];
            else if (ui->results[j].is_alias && !ui->results[i].is_alias) ui->results[j] = ui->results[i];
        }
        n = k;
    }
    if (n < MAX_RESULTS && alx_search_words(ui->cfg.pack, ui->query, 0, words, MAX_RESULTS, &nw) == ALX_OK) {
        for (i = 0; i < nw && n < MAX_RESULTS; i++) {
            size_t j;
            for (j = 0; j < n; j++)
                if (ui->results[j].article_id == words[i].article_id) break;
            if (j == n) ui->results[n++] = words[i];
        }
    }
    ui->n_results = (int)n;
}

static const char *result_item(alx_ui *ui, int i, char *buf, size_t cap, int *indent, int *dim) {
    const alx_search_hit *h = &ui->results[i];
    *indent = 0;
    *dim = 0;
    if (h->is_alias) {
        char target[ALX_TITLE_MAX + 1];
        if (alx_article_title(ui->cfg.pack, h->article_id, target, sizeof target) == ALX_OK &&
            strcmp(target, h->display) != 0) {
            snprintf(buf, cap, "%s \xE2\x86\x92 %s", h->display, target);
            return buf;
        }
    }
    return h->display;
}

static void render_search(alx_ui *ui) {
    alx_fb *fb = ui->cfg.fb;
    const alx_fontset *fs = ui->cfg.fonts;
    int y = ui->margin + ui->header_h, base, cell, i, cx, x;
    char q[QUERY_CAP + 8];
    draw_header(ui, "Search");
    /* query */
    base = y + ascent(ui, ALX_FONT_BOLD) + 4;
    snprintf(q, sizeof q, "%s_", ui->query);
    x = draw_trunc(ui, ALX_FONT_BOLD, ui->margin, base, content_w(ui), q, strlen(q), col(ui, ALX_COL_INK),
                   col(ui, ALX_COL_PAPER));
    (void)x;
    y += line_h(ui, ALX_FONT_BOLD) + 8;
    /* letter wheel */
    cell = line_h(ui, ALX_FONT_UI) + 6;
    {
        int count = content_w(ui) / cell, half;
        if (count % 2 == 0) count--;
        half = count / 2;
        cx = ui->margin + (content_w(ui) - count * cell) / 2;
        for (i = -half; i <= half; i++) {
            int k = ((ui->wheel + i) % WHEEL_N + WHEEL_N) % WHEEL_N, w;
            int sel = (i == 0) && !ui->in_results;
            uint8_t fg = sel ? col(ui, ALX_COL_SELECT_FG) : (i == 0 ? col(ui, ALX_COL_INK) : col(ui, ALX_COL_MUTED));
            uint8_t bg = sel ? col(ui, ALX_COL_SELECT_BG) : col(ui, ALX_COL_PAPER);
            int bx = cx + (i + half) * cell;
            if (sel) alx_fb_fill_rect(fb, bx, y, cell, cell, bg);
            if (i == 0) alx_fb_rect(fb, bx, y, cell, cell, col(ui, ALX_COL_RULE));
            w = alx_text_width(fs, i == 0 ? ALX_FONT_UI_BOLD : ALX_FONT_UI, WHEEL[k], strlen(WHEEL[k]));
            alx_draw_text(fb, fs, i == 0 ? ALX_FONT_UI_BOLD : ALX_FONT_UI, bx + (cell - w) / 2,
                          y + 3 + ascent(ui, ALX_FONT_UI), WHEEL[k], strlen(WHEEL[k]), fg, bg);
        }
    }
    y += cell + 10;
    alx_fb_hline(fb, ui->margin, y - 4, content_w(ui), col(ui, ALX_COL_RULE));
    if (ui->qlen && ui->n_results == 0) {
        alx_draw_text(fb, fs, ALX_FONT_ITALIC, ui->margin, y + ascent(ui, ALX_FONT_ITALIC) + 4, "No matching titles",
                      18, col(ui, ALX_COL_MUTED), col(ui, ALX_COL_PAPER));
    } else {
        draw_list(ui, y, fb->height - ui->status_h - 4, ui->n_results, ui->in_results ? ui->res_sel : -1,
                  result_item);
    }
    draw_status(ui, ui->in_results ? "Press: open \xC2\xB7 Hold: back to letters"
                                   : "Press: add letter \xC2\xB7 \xE2\x9C\x93 results \xC2\xB7 Hold: delete",
                NULL);
}

static alx_refresh handle_search(alx_ui *ui, alx_event ev) {
    if (ui->in_results) {
        switch (ev.type) {
        case ALX_EV_ROTATE: {
            int s = ui->res_sel + ev.delta;
            if (s < 0) s = 0;
            if (s >= ui->n_results) s = ui->n_results - 1;
            if (s == ui->res_sel) return ALX_REFRESH_NONE;
            ui->res_sel = s;
            return ALX_REFRESH_PARTIAL;
        }
        case ALX_EV_PRESS:
            open_from(ui, ui->results[ui->res_sel].article_id, BK_SEARCH);
            return ALX_REFRESH_FULL;
        case ALX_EV_BACK:
            ui->in_results = 0;
            return ALX_REFRESH_PARTIAL;
        default:
            return ALX_REFRESH_NONE;
        }
    }
    switch (ev.type) {
    case ALX_EV_ROTATE:
        ui->wheel = ((ui->wheel + ev.delta) % WHEEL_N + WHEEL_N) % WHEEL_N;
        return ALX_REFRESH_PARTIAL;
    case ALX_EV_PRESS:
        if (ui->wheel == WHEEL_GO) {
            if (ui->n_results == 0) return ALX_REFRESH_NONE;
            ui->in_results = 1;
            ui->res_sel = 0;
            return ALX_REFRESH_PARTIAL;
        }
        if (ui->wheel == WHEEL_DEL) {
            if (ui->qlen == 0) return ALX_REFRESH_NONE;
            ui->query[--ui->qlen] = '\0';
        } else if (ui->wheel == WHEEL_SPACE) {
            if (ui->qlen == 0 || ui->query[ui->qlen - 1] == ' ' || ui->qlen >= QUERY_CAP - 1)
                return ALX_REFRESH_NONE;
            ui->query[ui->qlen++] = ' ';
            ui->query[ui->qlen] = '\0';
        } else {
            if (ui->qlen >= QUERY_CAP - 1) return ALX_REFRESH_NONE;
            ui->query[ui->qlen++] = WHEEL[ui->wheel][0];
            ui->query[ui->qlen] = '\0';
        }
        run_search(ui);
        return ALX_REFRESH_PARTIAL;
    case ALX_EV_BACK:
        if (ui->qlen > 0) {
            ui->query[--ui->qlen] = '\0';
            run_search(ui);
            return ALX_REFRESH_PARTIAL;
        }
        ui->screen = SCR_HOME;
        return ALX_REFRESH_FULL;
    default:
        return ALX_REFRESH_NONE;
    }
}

/* ------------------------------------------------------------ home/menu */
static void build_home(alx_ui *ui) {
    ui->n_items = 0;
    ui->items[ui->n_items++] = MI_SEARCH;
    ui->items[ui->n_items++] = MI_RANDOM;
    if (alx_pack_main_article(ui->cfg.pack) != ALX_NO_ARTICLE) ui->items[ui->n_items++] = MI_MAIN;
    ui->items[ui->n_items++] = MI_HISTORY;
    ui->items[ui->n_items++] = MI_ABOUT;
}

static void build_menu(alx_ui *ui) {
    ui->n_items = 0;
    if (ui->menu_return == SCR_ARTICLE && ui->article != ALX_NO_ARTICLE) ui->items[ui->n_items++] = MI_CONTENTS;
    ui->items[ui->n_items++] = MI_SEARCH;
    ui->items[ui->n_items++] = MI_RANDOM;
    ui->items[ui->n_items++] = MI_HISTORY;
    ui->items[ui->n_items++] = MI_HOME;
    ui->items[ui->n_items++] = MI_ABOUT;
}

static const char *menu_item_text(alx_ui *ui, int i, char *buf, size_t cap, int *indent, int *dim) {
    (void)buf;
    (void)cap;
    *indent = 0;
    *dim = 0;
    return MENU_LABEL[ui->items[i]];
}

static void open_list(alx_ui *ui, list_t kind, screen_t ret);

static void activate(alx_ui *ui, menu_item it, back_kind from) {
    switch (it) {
    case MI_SEARCH:
        ui->screen = SCR_SEARCH;
        ui->in_results = 0;
        break;
    case MI_RANDOM:
        random_article(ui, from);
        break;
    case MI_MAIN:
        open_from(ui, alx_pack_main_article(ui->cfg.pack), from);
        break;
    case MI_HISTORY:
        open_list(ui, LIST_HISTORY, ui->screen == SCR_MENU ? ui->menu_return : ui->screen);
        break;
    case MI_HOME:
        ui->screen = SCR_HOME;
        build_home(ui);
        ui->sel = 0;
        break;
    case MI_ABOUT:
        if (!ui->about) build_about(ui);
        push_back(ui, from);
        if (show_article(ui, ALX_NO_ARTICLE, 0) != ALX_OK) ui->n_back--;
        break;
    case MI_CONTENTS:
        open_list(ui, LIST_CONTENTS, SCR_ARTICLE);
        break;
    }
}

static void render_home(alx_ui *ui) {
    char title[256];
    if (alx_pack_meta(ui->cfg.pack, "title", title, sizeof title) != ALX_OK) snprintf(title, sizeof title, "Alexandria");
    draw_header(ui, title);
    draw_list(ui, ui->margin + ui->header_h + 6, ui->cfg.fb->height - ui->status_h - 4, ui->n_items, ui->sel,
              menu_item_text);
    {
        char date[64], left[96];
        if (alx_pack_meta(ui->cfg.pack, "date", date, sizeof date) != ALX_OK) date[0] = '\0';
        snprintf(left, sizeof left, "%u articles%s%s", alx_pack_article_count(ui->cfg.pack), date[0] ? " \xC2\xB7 " : "",
                 date);
        draw_status(ui, left, NULL);
    }
}

static alx_refresh handle_list_nav(int *sel, int n, alx_event ev) {
    int s = *sel + ev.delta;
    if (s < 0) s = 0;
    if (s >= n) s = n - 1;
    if (s == *sel) return ALX_REFRESH_NONE;
    *sel = s;
    return ALX_REFRESH_PARTIAL;
}

/* ------------------------------------------------- contents and history */
static void open_list(alx_ui *ui, list_t kind, screen_t ret) {
    ui->list_kind = kind;
    ui->list_return = ret;
    ui->list_n = 0;
    ui->list_sel = 0;
    if (kind == LIST_CONTENTS) {
        uint32_t i;
        for (i = 0; i < ui->lay.n_lines; i++) {
            if (!(ui->lay.lines[i].flags & ALX_LINE_HEADING)) continue;
            if (ui->list_n == ui->list_cap) {
                uint32_t nc = ui->list_cap ? ui->list_cap * 2 : 32;
                uint32_t *np = (uint32_t *)ALX_REALLOC(ui->list_lines, nc * sizeof *np);
                if (!np) break;
                ui->list_lines = np;
                ui->list_cap = nc;
            }
            ui->list_lines[ui->list_n++] = i;
            if (i <= ui->top) ui->list_sel = (int)ui->list_n - 1;
        }
    } else {
        ui->list_n = (uint32_t)ui->n_visited;
    }
    ui->screen = SCR_LIST;
}

static const char *list_item(alx_ui *ui, int i, char *buf, size_t cap, int *indent, int *dim) {
    *dim = 0;
    *indent = 0;
    if (ui->list_kind == LIST_HISTORY) {
        if (alx_article_title(ui->cfg.pack, ui->visited[i], buf, cap) != ALX_OK) buf[0] = '\0';
        return buf;
    } else {
        const alx_line *ln = &ui->lay.lines[ui->list_lines[i]];
        size_t n = 0;
        uint32_t k;
        for (k = ln->first_run; k < ln->first_run + ln->n_runs && n + 2 < cap; k++) {
            const alx_run *r = &ui->lay.runs[k];
            size_t len = r->len < cap - n - 2 ? r->len : cap - n - 2;
            if (n) buf[n++] = ' ';
            memcpy(buf + n, alx_run_text(&ui->lay, r), len);
            n += len;
        }
        buf[n] = '\0';
        *indent = ln->heading_level > 2 ? ln->heading_level - 2 : 0;
        *dim = ln->heading_level == 1;
        return buf;
    }
}

static void render_list(alx_ui *ui) {
    draw_header(ui, ui->list_kind == LIST_CONTENTS ? "Contents" : "History");
    if (ui->list_n == 0) {
        alx_draw_text(ui->cfg.fb, ui->cfg.fonts, ALX_FONT_ITALIC, ui->margin,
                      ui->margin + ui->header_h + ascent(ui, ALX_FONT_ITALIC) + 6, "Nothing here yet", 16,
                      col(ui, ALX_COL_MUTED), col(ui, ALX_COL_PAPER));
    }
    draw_list(ui, ui->margin + ui->header_h + 6, ui->cfg.fb->height - ui->status_h - 4, (int)ui->list_n,
              ui->list_sel, list_item);
    draw_status(ui, ui->list_kind == LIST_CONTENTS ? ui->title : "Recently read", NULL);
}

static alx_refresh handle_list(alx_ui *ui, alx_event ev) {
    switch (ev.type) {
    case ALX_EV_ROTATE:
        return handle_list_nav(&ui->list_sel, (int)ui->list_n, ev);
    case ALX_EV_PRESS:
        if (ui->list_n == 0) return ALX_REFRESH_NONE;
        if (ui->list_kind == LIST_CONTENTS) {
            uint32_t line = ui->list_lines[ui->list_sel];
            ui->top = ui->cfg.scroll_lines ? line : ui->pages[page_of_line(ui, line)];
            ui->link = -1;
            ui->screen = SCR_ARTICLE;
        } else {
            open_from(ui, ui->visited[ui->list_sel], ui->list_return == SCR_ARTICLE ? BK_ARTICLE : BK_HOME);
        }
        return ALX_REFRESH_FULL;
    case ALX_EV_BACK:
        ui->screen = ui->list_return;
        if (ui->screen == SCR_HOME) build_home(ui);
        return ALX_REFRESH_FULL;
    default:
        return ALX_REFRESH_NONE;
    }
}

/* --------------------------------------------------------- article view */
static void render_article(alx_ui *ui) {
    uint32_t end = view_end(ui);
    char right[48];
    alx_layout_draw(&ui->lay, ui->cfg.fb, ui->cfg.fonts, ui->cfg.theme, ui->margin, ui->margin, ui->top, end,
                    ui->link);
    if (ui->cfg.scroll_lines) {
        uint32_t pct = ui->lay.n_lines ? (uint32_t)((uint64_t)end * 100 / ui->lay.n_lines) : 100;
        snprintf(right, sizeof right, "%u%%", pct);
    } else {
        snprintf(right, sizeof right, "%u / %u", page_of_line(ui, ui->top) + 1, ui->n_pages);
    }
    if (ui->link >= 0) {
        char target[ALX_TITLE_MAX + 8];
        char t[ALX_TITLE_MAX + 1];
        if (alx_article_title(ui->cfg.pack, ui->lay.links[ui->link].article, t, sizeof t) != ALX_OK) t[0] = '\0';
        snprintf(target, sizeof target, "\xE2\x86\x92 %s", t);
        draw_status(ui, target, right);
    } else {
        draw_status(ui, ui->title, right);
    }
}

static int link_visible(const alx_ui *ui, int32_t i, uint32_t end) {
    const alx_link *l = &ui->lay.links[i];
    return l->first_line != 0xFFFFFFFFu && l->first_line >= ui->top && l->first_line < end;
}

static void scroll_to_line(alx_ui *ui, uint32_t line) {
    if (ui->cfg.scroll_lines) {
        uint32_t end = view_end(ui);
        if (line < ui->top) ui->top = line;
        else if (line >= end) ui->top += line - end + 1;
    } else {
        ui->top = ui->pages[page_of_line(ui, line)];
    }
}

static alx_refresh handle_article(alx_ui *ui, alx_event ev) {
    uint32_t end = view_end(ui);
    if (ui->link >= 0) {
        switch (ev.type) {
        case ALX_EV_ROTATE: {
            int32_t i = ui->link, step = ev.delta > 0 ? 1 : -1, n = ev.delta > 0 ? ev.delta : -ev.delta;
            uint32_t old_top = ui->top;
            while (n > 0) {
                int32_t j = i + step;
                while (j >= 0 && j < (int32_t)ui->lay.n_links && ui->lay.links[j].first_line == 0xFFFFFFFFu)
                    j += step;
                if (j < 0 || j >= (int32_t)ui->lay.n_links) break;
                i = j;
                n--;
            }
            if (i == ui->link) return ALX_REFRESH_NONE;
            ui->link = i;
            scroll_to_line(ui, ui->lay.links[i].first_line);
            return ui->top != old_top ? ALX_REFRESH_FULL : ALX_REFRESH_PARTIAL;
        }
        case ALX_EV_PRESS:
            open_from(ui, ui->lay.links[ui->link].article, BK_ARTICLE);
            return ALX_REFRESH_FULL;
        case ALX_EV_BACK:
            ui->link = -1;
            return ALX_REFRESH_PARTIAL;
        default:
            return ALX_REFRESH_NONE;
        }
    }
    switch (ev.type) {
    case ALX_EV_ROTATE: {
        uint32_t old = ui->top;
        if (ui->cfg.scroll_lines) {
            int64_t t = (int64_t)ui->top + (int64_t)ev.delta * ui->cfg.scroll_lines;
            if (t < 0) t = 0;
            if (t >= (int64_t)ui->lay.n_lines) t = ui->lay.n_lines ? ui->lay.n_lines - 1 : 0;
            ui->top = (uint32_t)t;
        } else {
            int64_t pg = (int64_t)page_of_line(ui, ui->top) + ev.delta;
            if (pg < 0) pg = 0;
            if (pg >= (int64_t)ui->n_pages) pg = ui->n_pages - 1;
            ui->top = ui->pages[pg];
        }
        return ui->top != old ? ALX_REFRESH_FULL : ALX_REFRESH_NONE;
    }
    case ALX_EV_PRESS: {
        uint32_t i;
        for (i = 0; i < ui->lay.n_links; i++)
            if (link_visible(ui, (int32_t)i, end)) {
                ui->link = (int32_t)i;
                return ALX_REFRESH_PARTIAL;
            }
        return ALX_REFRESH_NONE;
    }
    case ALX_EV_BACK:
        go_back(ui);
        if (ui->screen == SCR_HOME) build_home(ui);
        return ALX_REFRESH_FULL;
    default:
        return ALX_REFRESH_NONE;
    }
}

/* ------------------------------------------------------------- public */
alx_status alx_ui_create(alx_ui **out, const alx_ui_config *cfg) {
    alx_ui *ui = (alx_ui *)ALX_MALLOC(sizeof *ui);
    *out = NULL;
    if (!ui) return ALX_E_NOMEM;
    memset(ui, 0, sizeof *ui);
    ui->cfg = *cfg;
    ui->rng = cfg->rng_seed ? cfg->rng_seed : 0x12345678u;
    ui->margin = cfg->fb->width / 24;
    if (ui->margin < 6) ui->margin = 6;
    ui->status_h = line_h(ui, ALX_FONT_SMALL) + 6;
    ui->header_h = line_h(ui, ALX_FONT_H2) + 8;
    ui->article = ALX_NO_ARTICLE;
    ui->link = -1;
    alx_layout_init(&ui->lay);
    ui->screen = SCR_HOME;
    build_home(ui);
    *out = ui;
    return ALX_OK;
}

void alx_ui_destroy(alx_ui *ui) {
    if (!ui) return;
    alx_layout_free(&ui->lay);
    ALX_FREE(ui->pages);
    ALX_FREE(ui->about);
    ALX_FREE(ui->list_lines);
    ALX_FREE(ui);
}

alx_refresh alx_ui_handle(alx_ui *ui, alx_event ev) {
    if (ev.type == ALX_EV_ROTATE && ev.delta == 0) return ALX_REFRESH_NONE;
    if (ev.type == ALX_EV_MENU) {
        if (ui->screen == SCR_MENU) {
            ui->screen = ui->menu_return;
            if (ui->screen == SCR_HOME) build_home(ui);
            return ALX_REFRESH_FULL;
        }
        ui->menu_return = ui->screen;
        build_menu(ui);
        ui->sel = 0;
        ui->screen = SCR_MENU;
        return ALX_REFRESH_FULL;
    }
    switch (ui->screen) {
    case SCR_HOME:
        if (ev.type == ALX_EV_ROTATE) return handle_list_nav(&ui->sel, ui->n_items, ev);
        if (ev.type == ALX_EV_PRESS) {
            activate(ui, ui->items[ui->sel], BK_HOME);
            return ALX_REFRESH_FULL;
        }
        return ALX_REFRESH_NONE;
    case SCR_MENU:
        if (ev.type == ALX_EV_ROTATE) return handle_list_nav(&ui->sel, ui->n_items, ev);
        if (ev.type == ALX_EV_PRESS) {
            menu_item it = ui->items[ui->sel];
            back_kind from = ui->menu_return == SCR_ARTICLE ? BK_ARTICLE
                             : ui->menu_return == SCR_SEARCH ? BK_SEARCH
                                                              : BK_HOME;
            ui->screen = ui->menu_return;
            activate(ui, it, from);
            return ALX_REFRESH_FULL;
        }
        if (ev.type == ALX_EV_BACK) {
            ui->screen = ui->menu_return;
            if (ui->screen == SCR_HOME) build_home(ui);
            return ALX_REFRESH_FULL;
        }
        return ALX_REFRESH_NONE;
    case SCR_SEARCH:
        return handle_search(ui, ev);
    case SCR_ARTICLE:
        return handle_article(ui, ev);
    case SCR_LIST:
        return handle_list(ui, ev);
    }
    return ALX_REFRESH_NONE;
}

void alx_ui_render(alx_ui *ui) {
    clear(ui);
    switch (ui->screen) {
    case SCR_HOME: render_home(ui); break;
    case SCR_MENU:
        draw_header(ui, "Menu");
        draw_list(ui, ui->margin + ui->header_h + 6, ui->cfg.fb->height - ui->status_h - 4, ui->n_items, ui->sel,
                  menu_item_text);
        draw_status(ui, "Press: choose \xC2\xB7 Hold: close", NULL);
        break;
    case SCR_SEARCH: render_search(ui); break;
    case SCR_ARTICLE: render_article(ui); break;
    case SCR_LIST: render_list(ui); break;
    }
}

const char *alx_ui_state(alx_ui *ui) {
    switch (ui->screen) {
    case SCR_HOME:
        snprintf(ui->state, sizeof ui->state, "home sel=%s", MENU_LABEL[ui->items[ui->sel]]);
        break;
    case SCR_MENU:
        snprintf(ui->state, sizeof ui->state, "menu sel=%s", MENU_LABEL[ui->items[ui->sel]]);
        break;
    case SCR_SEARCH:
        snprintf(ui->state, sizeof ui->state, "search q='%s' wheel=%s results=%d%s%d", ui->query, WHEEL[ui->wheel],
                 ui->n_results, ui->in_results ? " sel=" : " wheel_mode=", ui->in_results ? ui->res_sel : 1);
        break;
    case SCR_ARTICLE:
        if (ui->cfg.scroll_lines)
            snprintf(ui->state, sizeof ui->state, "article id=%d top=%u link=%d", (int)ui->article, ui->top,
                     (int)ui->link);
        else
            snprintf(ui->state, sizeof ui->state, "article id=%d page=%u/%u link=%d", (int)ui->article,
                     page_of_line(ui, ui->top) + 1, ui->n_pages, (int)ui->link);
        break;
    case SCR_LIST:
        snprintf(ui->state, sizeof ui->state, "%s sel=%d n=%u", ui->list_kind == LIST_CONTENTS ? "contents" : "history",
                 ui->list_sel, ui->list_n);
        break;
    }
    return ui->state;
}
