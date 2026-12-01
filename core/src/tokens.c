/* Article token stream iteration (docs/pack-format.md §6). No allocation.
 * SPDX-License-Identifier: MIT */
#include "alx_internal.h"

#include <string.h>

void alx_tok_init(alx_tok_iter *it, const uint8_t *body, uint32_t size) {
    it->body = body;
    it->size = size;
    it->pos = 0;
    it->failed = 0;
}

static alx_tok_type fail(alx_tok_iter *it, alx_token *t) {
    it->failed = 1;
    t->type = ALX_TOK_ERROR;
    return ALX_TOK_ERROR;
}

alx_tok_type alx_tok_next(alx_tok_iter *it, alx_token *t) {
    const uint8_t *b = it->body;
    uint32_t n = it->size, pos = it->pos;
    uint8_t c;
    memset(t, 0, sizeof *t);
    if (it->failed) return fail(it, t);
    if (pos >= n) {
        t->type = ALX_TOK_END;
        return ALX_TOK_END;
    }
    t->offset = pos;
    c = b[pos];
    if (c >= 0x20) {
        uint32_t end = pos;
        while (end < n && b[end] >= 0x20) end++;
        t->type = ALX_TOK_TEXT;
        t->data = b + pos;
        t->len = end - pos;
        it->pos = end;
        return t->type;
    }
    pos++;
    switch (c) {
    case 0x01:
        if (pos + 2 > n) return fail(it, t);
        t->type = ALX_TOK_BLOCK;
        t->block_type = b[pos];
        t->block_param = b[pos + 1];
        pos += 2;
        break;
    case 0x02: t->type = ALX_TOK_BOLD_ON; break;
    case 0x03: t->type = ALX_TOK_BOLD_OFF; break;
    case 0x04: t->type = ALX_TOK_ITALIC_ON; break;
    case 0x05: t->type = ALX_TOK_ITALIC_OFF; break;
    case 0x06: {
        size_t k = alx_uleb128(b + pos, n - pos, &t->link_target);
        if (!k) return fail(it, t);
        pos += (uint32_t)k;
        t->type = ALX_TOK_LINK_START;
        break;
    }
    case 0x07: t->type = ALX_TOK_LINK_END; break;
    case 0x08: t->type = ALX_TOK_CELL; break;
    case 0x0A: t->type = ALX_TOK_LINE_BREAK; break;
    case 0x10: t->type = ALX_TOK_SUP_ON; break;
    case 0x11: t->type = ALX_TOK_SUP_OFF; break;
    case 0x12: t->type = ALX_TOK_SUB_ON; break;
    case 0x13: t->type = ALX_TOK_SUB_OFF; break;
    case 0x1E: {
        uint32_t len;
        size_t k;
        if (pos >= n) return fail(it, t);
        t->ext_type = b[pos++];
        k = alx_uleb128(b + pos, n - pos, &len);
        if (!k) return fail(it, t);
        pos += (uint32_t)k;
        if (len > n - pos) return fail(it, t);
        t->type = ALX_TOK_EXT;
        t->data = b + pos;
        t->len = len;
        pos += len;
        break;
    }
    default:
        return fail(it, t);
    }
    it->pos = pos;
    return t->type;
}
