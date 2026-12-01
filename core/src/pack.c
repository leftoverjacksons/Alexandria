/* Pack open/close, metadata, article table, article loading.
 * SPDX-License-Identifier: MIT */
#include "alx_internal.h"

#include <string.h>

#include <zstd.h>

static const uint8_t PACK_MAGIC[8] = {'A', 'L', 'X', 'P', 'A', 'C', 'K', 0};
static const uint8_t VOL_MAGIC[8] = {'A', 'L', 'X', 'V', 'O', 'L', 0, 0};

static alx_status rd(alx_pack *p, uint16_t vol, uint64_t off, void *buf, size_t len) {
    return p->io.read_at(p->io.ctx, vol, off, buf, len);
}

static const alx_section *find_section(const alx_pack *p, uint32_t type) {
    uint32_t i;
    for (i = 0; i < p->section_count; i++)
        if (p->sections[i].type == type) return &p->sections[i];
    return NULL;
}

/* Grow-only buffer. */
static alx_status ensure(uint8_t **buf, uint32_t *cap, uint32_t need) {
    uint8_t *nb;
    if (need <= *cap && *buf) return ALX_OK;
    nb = (uint8_t *)ALX_REALLOC(*buf, need ? need : 1);
    if (!nb) return ALX_E_NOMEM;
    *buf = nb;
    *cap = need;
    return ALX_OK;
}

static alx_status parse_meta(alx_pack *p) {
    const alx_section *s = p->meta_sec;
    uint64_t pos = 4;
    uint32_t i;
    alx_status st;
    if (!s) return ALX_E_FORMAT;
    if (s->length < 4 || s->length > (1u << 20)) return ALX_E_CORRUPT;
    p->meta = (uint8_t *)ALX_MALLOC((size_t)s->length);
    if (!p->meta) return ALX_E_NOMEM;
    st = rd(p, s->volume, s->offset, p->meta, (size_t)s->length);
    if (st) return st;
    p->meta_count = alx_rd32(p->meta);
    /* Validate every record once so later accessors can trust the layout. */
    for (i = 0; i < p->meta_count; i++) {
        uint32_t kl, vl;
        if (pos + 2 > s->length) return ALX_E_CORRUPT;
        kl = alx_rd16(p->meta + pos);
        pos += 2 + kl;
        if (pos + 4 > s->length) return ALX_E_CORRUPT;
        vl = alx_rd32(p->meta + pos);
        pos += 4;
        if (vl > s->length - pos) return ALX_E_CORRUPT;
        pos += vl;
    }
    return ALX_OK;
}

static alx_status check_volumes(alx_pack *p) {
    uint16_t v;
    uint8_t hdr[ALX_VOL_HEADER_SIZE];
    for (v = 1; v < p->volume_count; v++) {
        alx_status st = rd(p, v, 0, hdr, sizeof hdr);
        if (st) return st;
        if (memcmp(hdr, VOL_MAGIC, 8) != 0) return ALX_E_FORMAT;
        if (alx_rd16(hdr + 8) != ALX_VERSION_MAJOR) return ALX_E_FORMAT;
        if (alx_rd16(hdr + 12) != v || alx_rd16(hdr + 14) != p->volume_count) return ALX_E_CORRUPT;
        if (memcmp(hdr + 16, p->uid, 8) != 0) return ALX_E_CORRUPT;
    }
    return ALX_OK;
}

alx_status alx_pack_open(alx_pack **out, const alx_io *io) {
    alx_pack *p;
    uint8_t hdr[ALX_HEADER_SIZE];
    uint8_t *dir = NULL;
    uint64_t dir_off;
    uint32_t i, dir_crc;
    alx_status st;

    *out = NULL;
    p = (alx_pack *)ALX_MALLOC(sizeof *p);
    if (!p) {
        if (io->close) io->close(io->ctx);
        return ALX_E_NOMEM;
    }
    memset(p, 0, sizeof *p);
    p->io = *io;

    st = rd(p, 0, 0, hdr, sizeof hdr);
    if (st) goto fail;
    st = ALX_E_FORMAT;
    if (memcmp(hdr, PACK_MAGIC, 8) != 0) goto fail;
    if (alx_rd16(hdr + 8) != ALX_VERSION_MAJOR) goto fail;
    if (alx_rd32(hdr + 16) < ALX_HEADER_SIZE) goto fail;
    p->section_count = alx_rd32(hdr + 20);
    dir_off = alx_rd64(hdr + 24);
    p->article_count = alx_rd32(hdr + 32);
    p->title_count = alx_rd32(hdr + 36);
    p->max_article_size = alx_rd32(hdr + 40);
    p->volume_count = alx_rd16(hdr + 44);
    p->main_article = alx_rd32(hdr + 48);
    dir_crc = alx_rd32(hdr + 52);
    memcpy(p->uid, hdr + 56, 8);
    if (p->section_count == 0 || p->section_count > ALX_MAX_SECTIONS || p->volume_count == 0) {
        st = ALX_E_CORRUPT;
        goto fail;
    }

    dir = (uint8_t *)ALX_MALLOC(p->section_count * ALX_DIR_ENTRY_SIZE);
    if (!dir) { st = ALX_E_NOMEM; goto fail; }
    st = rd(p, 0, dir_off, dir, p->section_count * ALX_DIR_ENTRY_SIZE);
    if (st) goto fail;
    if (alx_crc32(0, dir, p->section_count * ALX_DIR_ENTRY_SIZE) != dir_crc) {
        st = ALX_E_CORRUPT;
        goto fail;
    }
    for (i = 0; i < p->section_count; i++) {
        const uint8_t *e = dir + i * ALX_DIR_ENTRY_SIZE;
        alx_section *s = &p->sections[i];
        s->type = alx_rd32(e);
        s->volume = alx_rd16(e + 4);
        s->offset = alx_rd64(e + 8);
        s->length = alx_rd64(e + 16);
        s->crc = alx_rd32(e + 24);
        if (s->volume >= p->volume_count || s->offset > 0x7FFFFFFFu ||
            s->length > 0x7FFFFFFFu - s->offset) {
            st = ALX_E_CORRUPT;
            goto fail;
        }
    }
    ALX_FREE(dir);
    dir = NULL;

    p->strs = find_section(p, ALX_SEC_STRS);
    p->arti = find_section(p, ALX_SEC_ARTI);
    p->tidx = find_section(p, ALX_SEC_TIDX);
    p->meta_sec = find_section(p, ALX_SEC_META);
    p->widx = find_section(p, ALX_SEC_WIDX);
    if (p->widx) {
        if (p->widx->length % ALX_TIDX_ENTRY_SIZE || p->widx->length / ALX_TIDX_ENTRY_SIZE > 0xFFFFFFFFu) {
            st = ALX_E_CORRUPT;
            goto fail;
        }
        p->word_count = (uint32_t)(p->widx->length / ALX_TIDX_ENTRY_SIZE);
    }
    st = ALX_E_FORMAT;
    if (!p->strs || !p->arti || !p->tidx || !p->meta_sec) goto fail;
    st = ALX_E_CORRUPT;
    if (p->arti->length != (uint64_t)p->article_count * ALX_ARTI_ENTRY_SIZE) goto fail;
    if (p->tidx->length != (uint64_t)p->title_count * ALX_TIDX_ENTRY_SIZE) goto fail;
    if (p->main_article != ALX_NO_ARTICLE && p->main_article >= p->article_count) goto fail;

    st = parse_meta(p);
    if (st) goto fail;
    st = check_volumes(p);
    if (st) goto fail;

    p->dctx = ZSTD_createDCtx();
    if (!p->dctx) { st = ALX_E_NOMEM; goto fail; }
    {
        const alx_section *d = find_section(p, ALX_SEC_DICT);
        if (d) {
            uint8_t *dbuf;
            if (d->length > (16u << 20)) { st = ALX_E_CORRUPT; goto fail; }
            dbuf = (uint8_t *)ALX_MALLOC((size_t)d->length);
            if (!dbuf) { st = ALX_E_NOMEM; goto fail; }
            st = rd(p, d->volume, d->offset, dbuf, (size_t)d->length);
            if (st == ALX_OK) {
                p->ddict = ZSTD_createDDict(dbuf, (size_t)d->length);
                if (!p->ddict) st = ALX_E_CORRUPT;
            }
            ALX_FREE(dbuf);
            if (st) goto fail;
        }
    }
    *out = p;
    return ALX_OK;

fail:
    ALX_FREE(dir);
    alx_pack_close(p);
    return st;
}

alx_status alx_pack_open_file(alx_pack **out, const char *path) {
    alx_io io;
    alx_status st = alx_io_stdio_open(&io, path);
    *out = NULL;
    if (st) return st;
    return alx_pack_open(out, &io);
}

void alx_pack_close(alx_pack *p) {
    if (!p) return;
    if (p->ddict) ZSTD_freeDDict((ZSTD_DDict *)p->ddict);
    if (p->dctx) ZSTD_freeDCtx((ZSTD_DCtx *)p->dctx);
    if (p->io.close) p->io.close(p->io.ctx);
    ALX_FREE(p->meta);
    ALX_FREE(p->body_buf);
    ALX_FREE(p->stored_buf);
    ALX_FREE(p);
}

uint32_t alx_pack_article_count(const alx_pack *p) { return p->article_count; }
uint32_t alx_pack_title_count(const alx_pack *p) { return p->title_count; }
uint32_t alx_pack_word_count(const alx_pack *p) { return p->word_count; }
uint32_t alx_pack_volume_count(const alx_pack *p) { return p->volume_count; }
uint32_t alx_pack_max_article_size(const alx_pack *p) { return p->max_article_size; }
uint32_t alx_pack_main_article(const alx_pack *p) { return p->main_article; }
uint32_t alx_pack_meta_count(const alx_pack *p) { return p->meta_count; }

alx_status alx_pack_meta_at(const alx_pack *p, uint32_t index, const char **key, size_t *key_len,
                            const char **value, size_t *value_len) {
    uint64_t pos = 4;
    uint32_t i;
    if (index >= p->meta_count) return ALX_E_RANGE;
    for (i = 0;; i++) {
        uint32_t kl = alx_rd16(p->meta + pos);
        const uint8_t *k = p->meta + pos + 2;
        uint32_t vl;
        pos += 2 + kl;
        vl = alx_rd32(p->meta + pos);
        if (i == index) {
            *key = (const char *)k;
            *key_len = kl;
            *value = (const char *)(p->meta + pos + 4);
            *value_len = vl;
            return ALX_OK;
        }
        pos += 4 + vl;
    }
}

alx_status alx_pack_meta(const alx_pack *p, const char *key, char *buf, size_t cap) {
    uint32_t i;
    size_t klen = strlen(key);
    for (i = 0; i < p->meta_count; i++) {
        const char *k, *v;
        size_t kl, vl;
        alx_pack_meta_at(p, i, &k, &kl, &v, &vl);
        if (kl == klen && memcmp(k, key, kl) == 0) {
            if (cap) {
                size_t n = alx_utf8_truncate(v, vl, cap - 1);
                memcpy(buf, v, n);
                buf[n] = '\0';
            }
            return ALX_OK;
        }
    }
    return ALX_E_RANGE;
}

alx_status alx_read_string_prefix(alx_pack *p, uint32_t off, uint8_t *buf, size_t n, uint16_t *len_out) {
    uint8_t lb[2];
    uint16_t len;
    alx_status st;
    if ((uint64_t)off + 2 > p->strs->length) return ALX_E_CORRUPT;
    st = rd(p, p->strs->volume, p->strs->offset + off, lb, 2);
    if (st) return st;
    len = alx_rd16(lb);
    if ((uint64_t)off + 2 + len > p->strs->length) return ALX_E_CORRUPT;
    if (len_out) *len_out = len;
    if (n > len) n = len;
    if (n) return rd(p, p->strs->volume, p->strs->offset + off + 2, buf, n);
    return ALX_OK;
}

alx_status alx_read_string(alx_pack *p, uint32_t off, char *buf, size_t cap, uint16_t *len_out) {
    uint8_t lb[2];
    uint16_t len;
    size_t n;
    alx_status st;
    if ((uint64_t)off + 2 > p->strs->length) return ALX_E_CORRUPT;
    st = rd(p, p->strs->volume, p->strs->offset + off, lb, 2);
    if (st) return st;
    len = alx_rd16(lb);
    if ((uint64_t)off + 2 + len > p->strs->length) return ALX_E_CORRUPT;
    if (len_out) *len_out = len;
    if (!buf || !cap) return ALX_OK;
    /* Read one byte more than fits (if available) to truncate on a UTF-8
     * boundary correctly. */
    n = len < cap ? len : cap;
    if (n) {
        st = rd(p, p->strs->volume, p->strs->offset + off + 2, buf, n);
        if (st) return st;
    }
    n = alx_utf8_truncate(buf, n, len < cap ? len : cap - 1);
    buf[n] = '\0';
    return ALX_OK;
}

static alx_status read_arti(alx_pack *p, uint32_t id, uint8_t e[ALX_ARTI_ENTRY_SIZE]) {
    if (id >= p->article_count) return ALX_E_RANGE;
    return rd(p, p->arti->volume, p->arti->offset + (uint64_t)id * ALX_ARTI_ENTRY_SIZE, e,
              ALX_ARTI_ENTRY_SIZE);
}

alx_status alx_article_info_get(alx_pack *p, uint32_t id, alx_article_info *out) {
    uint8_t e[ALX_ARTI_ENTRY_SIZE];
    alx_status st = read_arti(p, id, e);
    if (st) return st;
    out->id = id;
    out->offset = alx_rd32(e);
    out->volume = alx_rd16(e + 4);
    out->codec = e[6];
    out->stored_size = alx_rd32(e + 8);
    out->body_size = alx_rd32(e + 12);
    return ALX_OK;
}

alx_status alx_article_title(alx_pack *p, uint32_t id, char *buf, size_t cap) {
    uint8_t e[ALX_ARTI_ENTRY_SIZE];
    alx_status st = read_arti(p, id, e);
    if (st) return st;
    return alx_read_string(p, alx_rd32(e + 16), buf, cap, NULL);
}

alx_status alx_article_load(alx_pack *p, uint32_t id, const uint8_t **body, uint32_t *size) {
    alx_article_info a;
    alx_status st = alx_article_info_get(p, id, &a);
    *body = NULL;
    *size = 0;
    if (st) return st;
    if (a.volume >= p->volume_count) return ALX_E_CORRUPT;
    if (a.body_size > p->max_article_size) return ALX_E_CORRUPT;
    if ((uint64_t)a.offset + a.stored_size > 0x7FFFFFFFu) return ALX_E_CORRUPT;
    if (a.body_size == 0) {
        static const uint8_t empty[1] = {0};
        *body = empty;
        return ALX_OK;
    }
    switch (a.codec) {
    case ALX_CODEC_STORED:
        if (a.stored_size != a.body_size) return ALX_E_CORRUPT;
        st = ensure(&p->body_buf, &p->body_cap, a.body_size);
        if (st) return st;
        st = rd(p, a.volume, a.offset, p->body_buf, a.stored_size);
        if (st) return st;
        break;
    case ALX_CODEC_ZSTD:
    case ALX_CODEC_ZSTD_DICT: {
        size_t r;
        if (a.codec == ALX_CODEC_ZSTD_DICT && !p->ddict) return ALX_E_CORRUPT;
        st = ensure(&p->stored_buf, &p->stored_cap, a.stored_size);
        if (st) return st;
        st = ensure(&p->body_buf, &p->body_cap, a.body_size);
        if (st) return st;
        st = rd(p, a.volume, a.offset, p->stored_buf, a.stored_size);
        if (st) return st;
        if (a.codec == ALX_CODEC_ZSTD_DICT)
            r = ZSTD_decompress_usingDDict((ZSTD_DCtx *)p->dctx, p->body_buf, a.body_size,
                                           p->stored_buf, a.stored_size, (const ZSTD_DDict *)p->ddict);
        else
            r = ZSTD_decompressDCtx((ZSTD_DCtx *)p->dctx, p->body_buf, a.body_size, p->stored_buf,
                                    a.stored_size);
        if (ZSTD_isError(r) || r != a.body_size) return ALX_E_CORRUPT;
        break;
    }
    default:
        return ALX_E_UNSUPPORTED;
    }
    *body = p->body_buf;
    *size = a.body_size;
    return ALX_OK;
}

alx_status alx_pack_verify(alx_pack *p) {
    uint8_t buf[4096];
    uint32_t i;
    for (i = 0; i < p->section_count; i++) {
        const alx_section *s = &p->sections[i];
        uint64_t pos = 0;
        uint32_t crc = 0;
        if (s->crc == 0) continue;
        while (pos < s->length) {
            size_t n = (size_t)((s->length - pos) < sizeof buf ? (s->length - pos) : sizeof buf);
            alx_status st = rd(p, s->volume, s->offset + pos, buf, n);
            if (st) return st;
            crc = alx_crc32(crc, buf, n);
            pos += n;
        }
        if (crc != s->crc) return ALX_E_CORRUPT;
    }
    return ALX_OK;
}
