/*
 * alx - inspect and read Alexandria packs from the terminal.
 *
 *   alx info   PACK
 *   alx search PACK QUERY [LIMIT]
 *   alx words  PACK QUERY [LIMIT]   (word-start index)
 *   alx show   PACK (TITLE | #ID) [--links]
 *   alx tokens PACK (TITLE | #ID)
 *   alx verify PACK
 *   alx bench  PACK [N]
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "alx/alx.h"

static int die(const char *what, alx_status st) {
    fprintf(stderr, "alx: %s: %s\n", what, alx_status_str(st));
    return 1;
}

static int resolve(alx_pack *p, const char *what, uint32_t *id) {
    if (what[0] == '#') {
        char *end;
        unsigned long v = strtoul(what + 1, &end, 10);
        if (*end || v >= alx_pack_article_count(p)) return 0;
        *id = (uint32_t)v;
        return 1;
    } else {
        alx_search_hit hit;
        size_t n;
        if (alx_search(p, what, 0, &hit, 1, &n) != ALX_OK || n == 0) return 0;
        *id = hit.article_id;
        return 1;
    }
}

static int cmd_info(alx_pack *p) {
    uint32_t i, main = alx_pack_main_article(p);
    char title[ALX_TITLE_MAX + 1];
    printf("Articles     %u\n", alx_pack_article_count(p));
    printf("Titles       %u\n", alx_pack_title_count(p));
    printf("Word entries %u\n", alx_pack_word_count(p));
    printf("Volumes      %u\n", alx_pack_volume_count(p));
    printf("Max article  %u bytes\n", alx_pack_max_article_size(p));
    if (main != ALX_NO_ARTICLE && alx_article_title(p, main, title, sizeof title) == ALX_OK)
        printf("Main article %u (%s)\n", main, title);
    for (i = 0; i < alx_pack_meta_count(p); i++) {
        const char *k, *v;
        size_t kl, vl;
        if (alx_pack_meta_at(p, i, &k, &kl, &v, &vl) == ALX_OK)
            printf("meta.%-14.*s %.*s\n", (int)kl, k, (int)vl, v);
    }
    return 0;
}

static int cmd_search(alx_pack *p, const char *q, int limit, int words) {
    alx_search_hit *hits = calloc((size_t)limit, sizeof *hits);
    size_t n, i;
    alx_status st;
    if (!hits) return die("search", ALX_E_NOMEM);
    st = words ? alx_search_words(p, q, 0, hits, (size_t)limit, &n) : alx_search(p, q, 0, hits, (size_t)limit, &n);
    if (st) {
        free(hits);
        return die("search", st);
    }
    for (i = 0; i < n; i++) {
        char target[ALX_TITLE_MAX + 1];
        alx_article_title(p, hits[i].article_id, target, sizeof target);
        if (hits[i].is_alias && strcmp(target, hits[i].display) != 0)
            printf("%7u  %s \xE2\x86\x92 %s\n", hits[i].article_id, hits[i].display, target);
        else
            printf("%7u  %s\n", hits[i].article_id, hits[i].display);
    }
    free(hits);
    return 0;
}

/* Plain-text rendering, identical to the Python reference (tokens.to_text)
 * so the two implementations can be compared byte for byte. */
static int cmd_show(alx_pack *p, const char *what, int raw_links) {
    uint32_t id, size;
    const uint8_t *body;
    char title[ALX_TITLE_MAX + 1];
    alx_tok_iter it;
    alx_token t;
    int first = 1;
    alx_status st;
    if (!resolve(p, what, &id)) {
        fprintf(stderr, "alx: not found: %s\n", what);
        return 1;
    }
    alx_article_title(p, id, title, sizeof title);
    st = alx_article_load(p, id, &body, &size);
    if (st) return die("load", st);
    printf("# %s  (#%u, %u bytes)\n", title, id, size);
    alx_tok_init(&it, body, size);
    while (alx_tok_next(&it, &t) != ALX_TOK_END) {
        switch (t.type) {
        case ALX_TOK_BLOCK:
            if (!first) putchar('\n');
            first = 0;
            switch (t.block_type) {
            case ALX_BLOCK_HEADING: {
                int i;
                for (i = 0; i < t.block_param; i++) putchar('#');
                putchar(' ');
                break;
            }
            case ALX_BLOCK_LIST_ITEM: {
                int i, depth = t.block_param & 0x7F;
                for (i = 1; i < depth; i++) fputs("  ", stdout);
                fputs((t.block_param & 0x80) ? "1. " : "- ", stdout);
                break;
            }
            case ALX_BLOCK_TABLE_ROW: fputs("| ", stdout); break;
            case ALX_BLOCK_QUOTE: fputs("> ", stdout); break;
            case ALX_BLOCK_NOTE: fputs("(note) ", stdout); break;
            default: break;
            }
            break;
        case ALX_TOK_TEXT: fwrite(t.data, 1, t.len, stdout); break;
        case ALX_TOK_CELL: fputs(" | ", stdout); break;
        case ALX_TOK_LINE_BREAK: putchar('\n'); break;
        case ALX_TOK_LINK_START:
            if (raw_links) printf("[#%u ", t.link_target);
            else putchar('[');
            break;
        case ALX_TOK_LINK_END: putchar(']'); break;
        case ALX_TOK_ERROR:
            fprintf(stderr, "alx: malformed token stream at %u\n", it.pos);
            return 1;
        default: break;
        }
    }
    putchar('\n');
    return 0;
}

static int cmd_tokens(alx_pack *p, const char *what) {
    static const char *names[] = {"END", "TEXT", "BLOCK", "BOLD_ON", "BOLD_OFF", "ITALIC_ON",
                                  "ITALIC_OFF", "LINK_START", "LINK_END", "CELL", "LINE_BREAK",
                                  "SUP_ON", "SUP_OFF", "SUB_ON", "SUB_OFF", "EXT", "ERROR"};
    uint32_t id, size;
    const uint8_t *body;
    alx_tok_iter it;
    alx_token t;
    alx_status st;
    if (!resolve(p, what, &id)) {
        fprintf(stderr, "alx: not found: %s\n", what);
        return 1;
    }
    st = alx_article_load(p, id, &body, &size);
    if (st) return die("load", st);
    alx_tok_init(&it, body, size);
    while (alx_tok_next(&it, &t) != ALX_TOK_END) {
        printf("%6u %-10s", t.offset, names[t.type]);
        if (t.type == ALX_TOK_TEXT) printf(" \"%.*s\"", (int)t.len, (const char *)t.data);
        if (t.type == ALX_TOK_BLOCK) printf(" type=%u param=%u", t.block_type, t.block_param);
        if (t.type == ALX_TOK_LINK_START) printf(" -> #%u", t.link_target);
        putchar('\n');
        if (t.type == ALX_TOK_ERROR) return 1;
    }
    return 0;
}

static int cmd_verify(alx_pack *p) {
    uint32_t id, n = alx_pack_article_count(p), bad = 0;
    alx_status st = alx_pack_verify(p);
    if (st) {
        printf("section CRC check: %s\n", alx_status_str(st));
        bad++;
    }
    for (id = 0; id < n; id++) {
        const uint8_t *body;
        uint32_t size;
        alx_tok_iter it;
        alx_token t;
        st = alx_article_load(p, id, &body, &size);
        if (st) {
            if (++bad <= 10) printf("article %u: %s\n", id, alx_status_str(st));
            continue;
        }
        alx_tok_init(&it, body, size);
        while (alx_tok_next(&it, &t) != ALX_TOK_END) {
            if (t.type == ALX_TOK_ERROR ||
                (t.type == ALX_TOK_LINK_START && t.link_target >= n)) {
                if (++bad <= 10) printf("article %u: bad token at %u\n", id, t.offset);
                break;
            }
        }
    }
    printf(bad ? "FAILED (%u problems)\n" : "OK\n", bad);
    return bad ? 1 : 0;
}

static double now(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1e9;
}

static int cmd_bench(alx_pack *p, int iters) {
    uint32_t n = alx_pack_article_count(p);
    uint32_t seed = 12345;
    double t0, t1;
    uint64_t bytes = 0;
    int i;
    static const char *queries[] = {"a", "hea", "heart attack", "myoc", "diab", "zz", "pneumo", "sepsis"};
    alx_search_hit hits[10];
    size_t nh;

    t0 = now();
    for (i = 0; i < iters; i++) {
        const uint8_t *body;
        uint32_t size;
        seed = seed * 1103515245u + 12345u;
        if (alx_article_load(p, (seed >> 8) % n, &body, &size) != ALX_OK) return die("load", ALX_E_CORRUPT);
        bytes += size;
    }
    t1 = now();
    printf("load:   %d random articles in %.3f s (%.3f ms each, %.1f MB/s decompressed)\n", iters, t1 - t0,
           (t1 - t0) * 1000 / iters, (double)bytes / (t1 - t0) / 1e6);
    t0 = now();
    for (i = 0; i < iters; i++) alx_search(p, queries[i % 8], 0, hits, 10, &nh);
    t1 = now();
    printf("search: %d queries (10 hits) in %.3f s (%.3f ms each)\n", iters, t1 - t0, (t1 - t0) * 1000 / iters);
    return 0;
}

int main(int argc, char **argv) {
    alx_pack *p;
    alx_status st;
    int rc;
    if (argc < 3) {
        fprintf(stderr,
                "usage: alx info PACK\n"
                "       alx search PACK QUERY [LIMIT]\n"
                "       alx words PACK QUERY [LIMIT]\n"
                "       alx show PACK (TITLE|#ID) [--links]\n"
                "       alx tokens PACK (TITLE|#ID)\n"
                "       alx verify PACK\n"
                "       alx bench PACK [N]\n");
        return 2;
    }
    st = alx_pack_open_file(&p, argv[2]);
    if (st) return die(argv[2], st);
    if (!strcmp(argv[1], "info")) rc = cmd_info(p);
    else if (!strcmp(argv[1], "search") && argc >= 4) rc = cmd_search(p, argv[3], argc >= 5 ? atoi(argv[4]) : 20, 0);
    else if (!strcmp(argv[1], "words") && argc >= 4) rc = cmd_search(p, argv[3], argc >= 5 ? atoi(argv[4]) : 20, 1);
    else if (!strcmp(argv[1], "show") && argc >= 4) rc = cmd_show(p, argv[3], argc >= 5 && !strcmp(argv[4], "--links"));
    else if (!strcmp(argv[1], "tokens") && argc >= 4) rc = cmd_tokens(p, argv[3]);
    else if (!strcmp(argv[1], "verify")) rc = cmd_verify(p);
    else if (!strcmp(argv[1], "bench")) rc = cmd_bench(p, argc >= 4 ? atoi(argv[3]) : 1000);
    else {
        fprintf(stderr, "alx: unknown command or missing argument\n");
        rc = 2;
    }
    alx_pack_close(p);
    return rc;
}
