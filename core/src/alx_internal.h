/* Internal definitions shared by the core sources. SPDX-License-Identifier: MIT */
#ifndef ALX_INTERNAL_H
#define ALX_INTERNAL_H

#include "alx/alx.h"

#ifndef ALX_MALLOC
#include <stdlib.h>
#define ALX_MALLOC(n) malloc(n)
#define ALX_REALLOC(p, n) realloc((p), (n))
#define ALX_FREE(p) free(p)
#endif

#define ALX_HEADER_SIZE 64u
#define ALX_VOL_HEADER_SIZE 32u
#define ALX_DIR_ENTRY_SIZE 32u
#define ALX_ARTI_ENTRY_SIZE 20u
#define ALX_TIDX_ENTRY_SIZE 12u
#define ALX_ALIAS_BIT 0x80000000u

#define ALX_FOURCC(a, b, c, d) \
    ((uint32_t)(a) | ((uint32_t)(b) << 8) | ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))
#define ALX_SEC_META ALX_FOURCC('M', 'E', 'T', 'A')
#define ALX_SEC_STRS ALX_FOURCC('S', 'T', 'R', 'S')
#define ALX_SEC_ARTI ALX_FOURCC('A', 'R', 'T', 'I')
#define ALX_SEC_TIDX ALX_FOURCC('T', 'I', 'D', 'X')
#define ALX_SEC_DICT ALX_FOURCC('D', 'I', 'C', 'T')
#define ALX_SEC_BLOB ALX_FOURCC('B', 'L', 'O', 'B')
#define ALX_SEC_WIDX ALX_FOURCC('W', 'I', 'D', 'X')

enum { ALX_CODEC_STORED = 0, ALX_CODEC_ZSTD = 1, ALX_CODEC_ZSTD_DICT = 2 };

typedef struct {
    uint32_t type;
    uint16_t volume;
    uint64_t offset;
    uint64_t length;
    uint32_t crc;
} alx_section;

#define ALX_MAX_SECTIONS 64

struct alx_pack {
    alx_io io;
    uint32_t article_count;
    uint32_t title_count;
    uint32_t max_article_size;
    uint32_t main_article;
    uint16_t volume_count;
    uint8_t uid[8];

    uint32_t section_count;
    alx_section sections[ALX_MAX_SECTIONS];
    const alx_section *strs, *arti, *tidx, *widx, *meta_sec;
    uint32_t word_count;

    uint8_t *meta;          /* META section bytes (small, kept in RAM) */
    uint32_t meta_count;

    void *dctx;             /* ZSTD_DCtx */
    void *ddict;            /* ZSTD_DDict, if the pack has a DICT */

    uint8_t *body_buf;      /* decompressed article (grow-only) */
    uint32_t body_cap;
    uint8_t *stored_buf;    /* compressed article (grow-only) */
    uint32_t stored_cap;
};

static inline uint16_t alx_rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline uint32_t alx_rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline uint64_t alx_rd64(const uint8_t *p) {
    return (uint64_t)alx_rd32(p) | ((uint64_t)alx_rd32(p + 4) << 32);
}

/* Read a STRS string record: returns its length, copies up to cap-1 bytes
 * (truncated on a UTF-8 boundary) plus NUL into buf if buf != NULL. */
alx_status alx_read_string(alx_pack *pack, uint32_t str_off, char *buf, size_t cap, uint16_t *len_out);
/* Read raw bytes [0, n) of a STRS string. */
alx_status alx_read_string_prefix(alx_pack *pack, uint32_t str_off, uint8_t *buf, size_t n,
                                  uint16_t *len_out);

size_t alx_utf8_truncate(const char *s, size_t len, size_t max);

#endif
