/* Minimal PNG writer. SPDX-License-Identifier: MIT */
#include "png.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static int chunk(FILE *f, const char *type, const uint8_t *data, uint32_t len) {
    uint8_t hdr[8];
    uint32_t crc;
    be32(hdr, len);
    memcpy(hdr + 4, type, 4);
    crc = alx_crc32(0, type, 4);
    crc = alx_crc32(crc, data, len);
    if (fwrite(hdr, 1, 8, f) != 8 || (len && fwrite(data, 1, len, f) != len)) return -1;
    be32(hdr, crc);
    return fwrite(hdr, 1, 4, f) == 4 ? 0 : -1;
}

int png_write_fb(const char *path, const alx_fb *fb, int scale) {
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n'};
    uint32_t w = (uint32_t)fb->width * (uint32_t)scale, h = (uint32_t)fb->height * (uint32_t)scale;
    uint32_t row = 1 + 3 * w, raw_len = row * h, nblocks = (raw_len + 65534) / 65535;
    uint32_t z_len = 2 + raw_len + 5 * nblocks + 4, x, y, a = 1, b = 0, pos, i;
    uint8_t ihdr[13], *raw, *z;
    FILE *f;
    int rc = -1;
    raw = (uint8_t *)malloc(raw_len);
    z = (uint8_t *)malloc(z_len);
    if (!raw || !z) goto done;
    for (y = 0; y < h; y++) {
        uint8_t *r = raw + y * row;
        const uint8_t *src = fb->pixels + (size_t)(y / (uint32_t)scale) * fb->width;
        r[0] = 0;
        for (x = 0; x < w; x++) {
            alx_rgb c = fb->palette->colors[src[x / (uint32_t)scale] % fb->palette->count];
            r[1 + 3 * x] = c.r; r[2 + 3 * x] = c.g; r[3 + 3 * x] = c.b;
        }
    }
    z[0] = 0x78; z[1] = 0x01;
    pos = 2;
    for (i = 0; i < raw_len; i += 65535) {
        uint32_t n = raw_len - i < 65535 ? raw_len - i : 65535;
        z[pos++] = (uint8_t)(i + n >= raw_len);
        z[pos++] = (uint8_t)n; z[pos++] = (uint8_t)(n >> 8);
        z[pos++] = (uint8_t)~n; z[pos++] = (uint8_t)(~n >> 8);
        memcpy(z + pos, raw + i, n);
        pos += n;
    }
    for (i = 0; i < raw_len; i++) { a = (a + raw[i]) % 65521; b = (b + a) % 65521; }
    be32(z + pos, (b << 16) | a);
    pos += 4;
    be32(ihdr, w); be32(ihdr + 4, h);
    ihdr[8] = 8; ihdr[9] = 2; ihdr[10] = ihdr[11] = ihdr[12] = 0;
    f = fopen(path, "wb");
    if (!f) goto done;
    if (fwrite(sig, 1, 8, f) == 8 && !chunk(f, "IHDR", ihdr, 13) && !chunk(f, "IDAT", z, pos) &&
        !chunk(f, "IEND", NULL, 0))
        rc = 0;
    if (fclose(f) != 0) rc = -1;
done:
    free(raw);
    free(z);
    return rc;
}
