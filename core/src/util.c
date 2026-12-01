/* Utilities: status strings, CRC-32, LEB128, UTF-8, query normalisation.
 * SPDX-License-Identifier: MIT */
#include "alx_internal.h"

const char *alx_status_str(alx_status s) {
    switch (s) {
    case ALX_OK: return "ok";
    case ALX_E_IO: return "I/O error";
    case ALX_E_FORMAT: return "not a supported pack";
    case ALX_E_NOMEM: return "out of memory";
    case ALX_E_RANGE: return "out of range";
    case ALX_E_CORRUPT: return "corrupt data";
    case ALX_E_UNSUPPORTED: return "unsupported";
    }
    return "unknown error";
}

/* CRC-32 (IEEE 802.3, reflected, as zlib), nibble table: 64 bytes of const
 * data, two lookups per byte. */
static const uint32_t crc_nibble[16] = {
    0x00000000u, 0x1DB71064u, 0x3B6E20C8u, 0x26D930ACu, 0x76DC4190u, 0x6B6B51F4u,
    0x4DB26158u, 0x5005713Cu, 0xEDB88320u, 0xF00F9344u, 0xD6D6A3E8u, 0xCB61B38Cu,
    0x9B64C2B0u, 0x86D3D2D4u, 0xA00AE278u, 0xBDBDF21Cu,
};

uint32_t alx_crc32(uint32_t crc, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    crc = ~crc;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ crc_nibble[crc & 15];
        crc = (crc >> 4) ^ crc_nibble[crc & 15];
    }
    return ~crc;
}

size_t alx_uleb128(const uint8_t *p, size_t avail, uint32_t *value) {
    uint32_t v = 0;
    size_t i;
    for (i = 0; i < 5 && i < avail; i++) {
        uint8_t b = p[i];
        if (i == 4 && (b & 0xF0)) return 0; /* would overflow 32 bits */
        v |= (uint32_t)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) {
            *value = v;
            return i + 1;
        }
    }
    return 0;
}

size_t alx_utf8_truncate(const char *s, size_t len, size_t max) {
    if (len <= max) return len;
    /* Back up over continuation bytes (10xxxxxx). */
    while (max > 0 && ((unsigned char)s[max] & 0xC0) == 0x80) max--;
    return max;
}

/* docs/pack-format.md §5.1, ASCII rules: lowercase letters and digits are
 * kept, apostrophes/backticks deleted, other ASCII becomes a space, runs of
 * spaces collapse, ends are trimmed. Non-ASCII bytes pass through. */
size_t alx_normalize_query(const char *in, char *out, size_t cap) {
    size_t n = 0;
    int pending_space = 0, truncated = 0;
    const unsigned char *p = (const unsigned char *)in;
    if (cap == 0) return 0;
    for (; *p && !truncated; p++) {
        unsigned char c = *p;
        unsigned char o;
        if (c == '\'' || c == '`') continue;
        if (c >= 'A' && c <= 'Z') o = (unsigned char)(c + 32);
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 0x80) o = c;
        else {
            pending_space = 1;
            continue;
        }
        if (pending_space && n > 0) {
            if (n + 1 >= cap) { truncated = 1; break; }
            out[n++] = ' ';
        }
        pending_space = 0;
        if (n + 1 >= cap) { truncated = 1; break; }
        out[n++] = (char)o;
    }
    /* After truncation, drop any trailing non-ASCII bytes so no partial
     * UTF-8 sequence remains (a shorter prefix still searches correctly). */
    if (truncated)
        while (n > 0 && ((unsigned char)out[n - 1] & 0x80)) n--;
    while (n > 0 && out[n - 1] == ' ') n--;
    out[n] = '\0';
    return n;
}
