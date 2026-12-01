/*
 * alx-shot - render one page of an article to PNG using a display profile.
 *
 *   alx-shot PACK FONTDIR PROFILE (TITLE|#ID) PAGE OUT.png [--select N] [--scale S]
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alx/alx.h"
#include "alx/layout.h"
#include "alx/profile.h"
#include "png.h"

int main(int argc, char **argv) {
    alx_pack *p;
    alx_fontset *fs;
    const alx_display_profile *prof;
    alx_fb fb;
    alx_layout lay;
    alx_layout_params pp;
    const uint8_t *body;
    uint32_t size, id, first = 0, end = 0, page, i;
    char path[1024], title[ALX_TITLE_MAX + 1];
    int margin, scale = 1, sel = -1;
    alx_status st;
    if (argc < 7) {
        fprintf(stderr, "usage: alx-shot PACK FONTDIR PROFILE (TITLE|#ID) PAGE OUT.png [--select N] [--scale S]\n");
        return 2;
    }
    for (i = 7; i + 1 < (uint32_t)argc; i += 2) {
        if (!strcmp(argv[i], "--select")) sel = atoi(argv[i + 1]);
        if (!strcmp(argv[i], "--scale")) scale = atoi(argv[i + 1]);
    }
    prof = alx_display_profile_find(argv[3]);
    if (!prof) { fprintf(stderr, "unknown profile %s\n", argv[3]); return 2; }
    if ((st = alx_pack_open_file(&p, argv[1]))) { fprintf(stderr, "pack: %s\n", alx_status_str(st)); return 1; }
    snprintf(path, sizeof path, "%s/%s", argv[2], prof->font_file);
    if ((st = alx_fontset_load_file(&fs, path))) { fprintf(stderr, "font %s: %s\n", path, alx_status_str(st)); return 1; }
    if (argv[4][0] == '#') id = (uint32_t)strtoul(argv[4] + 1, NULL, 10);
    else {
        alx_search_hit hit;
        size_t n;
        if (alx_search(p, argv[4], 0, &hit, 1, &n) || !n) { fprintf(stderr, "not found\n"); return 1; }
        id = hit.article_id;
    }
    alx_article_title(p, id, title, sizeof title);
    if ((st = alx_article_load(p, id, &body, &size))) { fprintf(stderr, "load: %s\n", alx_status_str(st)); return 1; }
    if (alx_fb_init(&fb, prof->width, prof->height, &prof->palette)) return 1;
    margin = prof->width / 24;
    pp.width = (uint16_t)(prof->width - 2 * margin);
    pp.para_spacing = (uint16_t)(prof->ppi / 12);
    pp.indent = (uint16_t)(prof->ppi / 4);
    alx_layout_init(&lay);
    st = alx_layout_article(&lay, fs, &pp, title, body, size);
    if (st) fprintf(stderr, "layout: %s\n", alx_status_str(st));
    page = (uint32_t)atoi(argv[5]);
    for (i = 0; i <= page; i++) {
        first = end;
        end = alx_layout_page_end(&lay, first, prof->height - 2 * margin);
    }
    alx_fb_fill_rect(&fb, 0, 0, fb.width, fb.height, prof->theme.c[ALX_COL_PAPER]);
    alx_layout_draw(&lay, &fb, fs, &prof->theme, margin, margin, first, end, sel);
    if (png_write_fb(argv[6], &fb, scale)) { fprintf(stderr, "png write failed\n"); return 1; }
    printf("%s: %u lines, %u runs, %u links, height %d px; page %u = lines %u..%u\n", title, lay.n_lines,
           lay.n_runs, lay.n_links, lay.height, page, first, end);
    alx_layout_free(&lay);
    alx_fb_free(&fb);
    alx_fontset_free(fs);
    alx_pack_close(p);
    return 0;
}
