/* Prefix search over the title index (TIDX) and the optional word-start
 * index (WIDX), docs/pack-format.md §5. Both are binary-searched on storage;
 * nothing is cached in RAM.
 * SPDX-License-Identifier: MIT */
#include "alx_internal.h"

#include <string.h>

#define QUERY_MAX 256

typedef struct {
    const alx_section *sec;
    uint32_t count;
} index_ref;

static alx_status read_entry(alx_pack *p, index_ref ix, uint32_t i, uint32_t *key, uint32_t *disp,
                             uint32_t *tgt) {
    uint8_t e[ALX_TIDX_ENTRY_SIZE];
    alx_status st;
    if (i >= ix.count) return ALX_E_RANGE;
    st = p->io.read_at(p->io.ctx, ix.sec->volume, ix.sec->offset + (uint64_t)i * ALX_TIDX_ENTRY_SIZE, e,
                       sizeof e);
    if (st) return st;
    *key = alx_rd32(e);
    *disp = alx_rd32(e + 4);
    *tgt = alx_rd32(e + 8);
    return ALX_OK;
}

/* Compare key i with q (memcmp order). Sets *prefix if q is a prefix of key. */
static alx_status cmp_key(alx_pack *p, index_ref ix, uint32_t i, const char *q, size_t qlen, int *cmp,
                          int *prefix) {
    uint32_t koff, d, t;
    uint8_t buf[QUERY_MAX];
    uint16_t klen;
    size_t n;
    int c;
    alx_status st = read_entry(p, ix, i, &koff, &d, &t);
    if (st) return st;
    st = alx_read_string_prefix(p, koff, buf, qlen, &klen);
    if (st) return st;
    n = klen < qlen ? klen : qlen;
    c = n ? memcmp(buf, q, n) : 0;
    if (c == 0) {
        if (klen < qlen) c = -1;
        else c = (klen > qlen) ? 1 : 0;
        *prefix = (klen >= qlen);
    } else {
        *prefix = 0;
    }
    *cmp = c;
    return ALX_OK;
}

static alx_status lower_bound(alx_pack *p, index_ref ix, const char *q, size_t qlen, uint32_t *index) {
    uint32_t lo = 0, hi = ix.count;
    if (qlen >= QUERY_MAX) return ALX_E_RANGE;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        int c, pre;
        alx_status st = cmp_key(p, ix, mid, q, qlen, &c, &pre);
        if (st) return st;
        if (c < 0) lo = mid + 1;
        else hi = mid;
    }
    *index = lo;
    return ALX_OK;
}

static alx_status search_index(alx_pack *p, index_ref ix, const char *query, uint32_t skip,
                               alx_search_hit *hits, size_t max_hits, size_t *n_hits) {
    char q[QUERY_MAX];
    size_t qlen = alx_normalize_query(query, q, sizeof q);
    uint32_t i;
    size_t n = 0;
    alx_status st;
    *n_hits = 0;
    if (!ix.sec || ix.count == 0) return ALX_OK;
    st = lower_bound(p, ix, q, qlen, &i);
    if (st) return st;
    if ((uint64_t)i + skip > ix.count) return ALX_OK;
    i += skip;
    for (; i < ix.count && n < max_hits; i++) {
        uint32_t koff, doff, tgt;
        int c, pre;
        st = cmp_key(p, ix, i, q, qlen, &c, &pre);
        if (st) return st;
        if (!pre) break;
        st = read_entry(p, ix, i, &koff, &doff, &tgt);
        if (st) return st;
        hits[n].title_index = i;
        hits[n].article_id = tgt & ~ALX_ALIAS_BIT;
        hits[n].is_alias = (uint8_t)((tgt & ALX_ALIAS_BIT) ? 1 : 0);
        if (hits[n].article_id >= p->article_count) return ALX_E_CORRUPT;
        st = alx_read_string(p, doff, hits[n].display, sizeof hits[n].display, NULL);
        if (st) return st;
        n++;
    }
    *n_hits = n;
    return ALX_OK;
}

alx_status alx_search_lower_bound(alx_pack *p, const char *q, size_t qlen, uint32_t *index) {
    index_ref ix;
    ix.sec = p->tidx;
    ix.count = p->title_count;
    return lower_bound(p, ix, q, qlen, index);
}

alx_status alx_search(alx_pack *p, const char *query, uint32_t skip, alx_search_hit *hits,
                      size_t max_hits, size_t *n_hits) {
    index_ref ix;
    ix.sec = p->tidx;
    ix.count = p->title_count;
    return search_index(p, ix, query, skip, hits, max_hits, n_hits);
}

alx_status alx_search_words(alx_pack *p, const char *query, uint32_t skip, alx_search_hit *hits,
                            size_t max_hits, size_t *n_hits) {
    index_ref ix;
    ix.sec = p->widx;
    ix.count = p->word_count;
    return search_index(p, ix, query, skip, hits, max_hits, n_hits);
}
