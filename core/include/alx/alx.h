/*
 * Alexandria core library - public API.
 *
 * Portable C99. Reads Alexandria packs (docs/pack-format.md): metadata,
 * title search, article loading and token iteration.
 *
 * Memory: all allocation goes through ALX_MALLOC / ALX_REALLOC / ALX_FREE
 * (override them at compile time, e.g. to route allocations to PSRAM).
 * There is no global mutable state; a pack handle must not be used from two
 * threads at once.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ALX_H
#define ALX_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ALX_VERSION_MAJOR 1
#define ALX_VERSION_MINOR 1

/* Longest display title returned by the search API (bytes, excluding NUL).
 * MediaWiki limits titles to 255 bytes. Longer titles are truncated on a
 * UTF-8 character boundary. */
#define ALX_TITLE_MAX 255

#define ALX_NO_ARTICLE 0xFFFFFFFFu

typedef enum {
    ALX_OK = 0,
    ALX_E_IO = -1,          /* read failed or file missing */
    ALX_E_FORMAT = -2,      /* not a pack, or an unsupported version */
    ALX_E_NOMEM = -3,       /* allocation failed */
    ALX_E_RANGE = -4,       /* argument out of range / key not found */
    ALX_E_CORRUPT = -5,     /* inconsistent data (bad offsets, CRC, codec) */
    ALX_E_UNSUPPORTED = -6  /* valid but not supported by this build */
} alx_status;

const char *alx_status_str(alx_status s);

/* ------------------------------------------------------------------------
 * I/O abstraction. A pack is read only through read_at(), so the library
 * works with stdio, ESP-IDF's VFS, Android file descriptors, or memory.
 * ---------------------------------------------------------------------- */
typedef struct alx_io {
    void *ctx;
    /* Read exactly len bytes from volume `volume` at `offset`. */
    alx_status (*read_at)(void *ctx, uint16_t volume, uint64_t offset, void *buf, size_t len);
    /* Release ctx. May be NULL. */
    void (*close)(void *ctx);
} alx_io;

/* stdio implementation: volume 0 is `path`, volume n is `path.n`. */
alx_status alx_io_stdio_open(alx_io *io, const char *path);

/* ------------------------------------------------------------------------
 * Packs
 * ---------------------------------------------------------------------- */
typedef struct alx_pack alx_pack;

/* Takes ownership of *io (closed by alx_pack_close, or on failure). */
alx_status alx_pack_open(alx_pack **out, const alx_io *io);
/* Convenience: stdio I/O + alx_pack_open. */
alx_status alx_pack_open_file(alx_pack **out, const char *path);
void alx_pack_close(alx_pack *pack);

uint32_t alx_pack_article_count(const alx_pack *pack);
uint32_t alx_pack_title_count(const alx_pack *pack);
/* Entries in the optional word-start index (0 if the pack has none). */
uint32_t alx_pack_word_count(const alx_pack *pack);
uint32_t alx_pack_volume_count(const alx_pack *pack);
uint32_t alx_pack_max_article_size(const alx_pack *pack);
/* ALX_NO_ARTICLE if the pack defines no main article. */
uint32_t alx_pack_main_article(const alx_pack *pack);

/* Metadata value for `key`, NUL-terminated and truncated to cap-1 bytes.
 * Returns ALX_E_RANGE if the key is absent. */
alx_status alx_pack_meta(const alx_pack *pack, const char *key, char *buf, size_t cap);
/* Iterate metadata: index 0..count-1. */
uint32_t alx_pack_meta_count(const alx_pack *pack);
alx_status alx_pack_meta_at(const alx_pack *pack, uint32_t index,
                            const char **key, size_t *key_len,
                            const char **value, size_t *value_len);

/* Verify all section CRCs (reads the whole pack; slow on large packs). */
alx_status alx_pack_verify(alx_pack *pack);

/* ------------------------------------------------------------------------
 * Articles
 * ---------------------------------------------------------------------- */
typedef struct {
    uint32_t id;
    uint16_t volume;
    uint8_t codec;
    uint32_t offset;
    uint32_t stored_size;
    uint32_t body_size;
} alx_article_info;

alx_status alx_article_info_get(alx_pack *pack, uint32_t id, alx_article_info *out);
/* Display title, NUL-terminated, truncated on a UTF-8 boundary. */
alx_status alx_article_title(alx_pack *pack, uint32_t id, char *buf, size_t cap);

/* Load (and decompress) an article body. On success *body points into a
 * buffer owned by the pack; it stays valid until the next alx_article_load
 * or alx_pack_close on the same pack. An empty article has size 0. */
alx_status alx_article_load(alx_pack *pack, uint32_t id, const uint8_t **body, uint32_t *size);

/* ------------------------------------------------------------------------
 * Search (docs/pack-format.md §5)
 * ---------------------------------------------------------------------- */

/* Normalise a query (ASCII rules of §5.1; other bytes pass through).
 * Returns the output length; out is always NUL-terminated if cap > 0. */
size_t alx_normalize_query(const char *in, char *out, size_t cap);

typedef struct {
    uint32_t title_index;   /* position in the title index */
    uint32_t article_id;
    uint8_t is_alias;       /* 1 if this title is a redirect */
    char display[ALX_TITLE_MAX + 1];
} alx_search_hit;

/* Find titles whose key starts with the normalised query. Results start at
 * the `skip`-th match (for paging). An empty query matches every title. */
alx_status alx_search(alx_pack *pack, const char *query, uint32_t skip,
                      alx_search_hit *hits, size_t max_hits, size_t *n_hits);

/* Like alx_search, but over the word-start index (WIDX, format 1.1): finds
 * titles containing a word (other than the first) that starts with the
 * query. Returns no hits if the pack has no word index. */
alx_status alx_search_words(alx_pack *pack, const char *query, uint32_t skip,
                            alx_search_hit *hits, size_t max_hits, size_t *n_hits);

/* Title-index position of the first key >= normalised query. */
alx_status alx_search_lower_bound(alx_pack *pack, const char *normalized_query,
                                  size_t query_len, uint32_t *index);

/* ------------------------------------------------------------------------
 * Token iteration (docs/pack-format.md §6)
 * ---------------------------------------------------------------------- */
enum {
    ALX_BLOCK_PARAGRAPH = 1,
    ALX_BLOCK_HEADING = 2,
    ALX_BLOCK_LIST_ITEM = 3,
    ALX_BLOCK_TABLE_ROW = 4,
    ALX_BLOCK_QUOTE = 5,
    ALX_BLOCK_PREFORMATTED = 6,
    ALX_BLOCK_CAPTION = 7,
    ALX_BLOCK_NOTE = 8,
    ALX_BLOCK_DEF_TERM = 9,
    ALX_BLOCK_DEF_DESC = 10
};

typedef enum {
    ALX_TOK_END = 0,
    ALX_TOK_TEXT,
    ALX_TOK_BLOCK,
    ALX_TOK_BOLD_ON,
    ALX_TOK_BOLD_OFF,
    ALX_TOK_ITALIC_ON,
    ALX_TOK_ITALIC_OFF,
    ALX_TOK_LINK_START,
    ALX_TOK_LINK_END,
    ALX_TOK_CELL,
    ALX_TOK_LINE_BREAK,
    ALX_TOK_SUP_ON,
    ALX_TOK_SUP_OFF,
    ALX_TOK_SUB_ON,
    ALX_TOK_SUB_OFF,
    ALX_TOK_EXT,
    ALX_TOK_ERROR       /* malformed stream; iteration stops */
} alx_tok_type;

typedef struct {
    alx_tok_type type;
    const uint8_t *data;    /* TEXT: UTF-8 bytes (not NUL-terminated); EXT: payload */
    uint32_t len;           /* TEXT/EXT length */
    uint8_t block_type;     /* BLOCK */
    uint8_t block_param;    /* BLOCK */
    uint8_t ext_type;       /* EXT */
    uint32_t link_target;   /* LINK_START: article ID */
    uint32_t offset;        /* byte offset of the token in the body */
} alx_token;

typedef struct {
    const uint8_t *body;
    uint32_t size;
    uint32_t pos;
    int failed;
} alx_tok_iter;

void alx_tok_init(alx_tok_iter *it, const uint8_t *body, uint32_t size);
/* Returns the token type (also stored in out->type). */
alx_tok_type alx_tok_next(alx_tok_iter *it, alx_token *out);

/* ------------------------------------------------------------------------
 * Utilities
 * ---------------------------------------------------------------------- */
uint32_t alx_crc32(uint32_t crc, const void *data, size_t len);
/* Decode unsigned LEB128 (max 5 bytes). Returns bytes consumed, 0 on error. */
size_t alx_uleb128(const uint8_t *p, size_t avail, uint32_t *value);

#ifdef __cplusplus
}
#endif

#endif /* ALX_H */
