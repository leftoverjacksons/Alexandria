/* stdio-backed alx_io. Volumes are opened lazily.
 * Volumes are < 2 GiB, so plain fseek(long) suffices on 32-bit targets.
 * SPDX-License-Identifier: MIT */
#include "alx_internal.h"

#include <stdio.h>
#include <string.h>

#define ALX_STDIO_MAX_OPEN 4

typedef struct {
    char *path;
    struct {
        uint16_t volume;
        FILE *f;
        uint32_t last_use;
    } open[ALX_STDIO_MAX_OPEN];
    uint32_t clock;
} stdio_ctx;

static FILE *get_file(stdio_ctx *c, uint16_t volume) {
    int i, victim = 0;
    for (i = 0; i < ALX_STDIO_MAX_OPEN; i++) {
        if (c->open[i].f && c->open[i].volume == volume) {
            c->open[i].last_use = ++c->clock;
            return c->open[i].f;
        }
    }
    for (i = 0; i < ALX_STDIO_MAX_OPEN; i++) {
        if (!c->open[i].f) { victim = i; break; }
        if (c->open[i].last_use < c->open[victim].last_use) victim = i;
    }
    if (c->open[victim].f) fclose(c->open[victim].f);
    c->open[victim].f = NULL;
    {
        size_t plen = strlen(c->path);
        char *name = (char *)ALX_MALLOC(plen + 8);
        FILE *f;
        if (!name) return NULL;
        if (volume == 0) memcpy(name, c->path, plen + 1);
        else sprintf(name, "%s.%u", c->path, (unsigned)volume);
        f = fopen(name, "rb");
        ALX_FREE(name);
        if (!f) return NULL;
        c->open[victim].f = f;
        c->open[victim].volume = volume;
        c->open[victim].last_use = ++c->clock;
        return f;
    }
}

static alx_status stdio_read_at(void *vctx, uint16_t volume, uint64_t offset, void *buf, size_t len) {
    stdio_ctx *c = (stdio_ctx *)vctx;
    FILE *f;
    if (offset > 0x7FFFFFFFu || len > 0x7FFFFFFFu - offset) return ALX_E_CORRUPT;
    f = get_file(c, volume);
    if (!f) return ALX_E_IO;
    if (fseek(f, (long)offset, SEEK_SET) != 0) return ALX_E_IO;
    if (len && fread(buf, 1, len, f) != len) return ALX_E_IO;
    return ALX_OK;
}

static void stdio_close(void *vctx) {
    stdio_ctx *c = (stdio_ctx *)vctx;
    int i;
    if (!c) return;
    for (i = 0; i < ALX_STDIO_MAX_OPEN; i++)
        if (c->open[i].f) fclose(c->open[i].f);
    ALX_FREE(c->path);
    ALX_FREE(c);
}

alx_status alx_io_stdio_open(alx_io *io, const char *path) {
    stdio_ctx *c;
    size_t n = strlen(path);
    FILE *probe = fopen(path, "rb");
    if (!probe) return ALX_E_IO;
    fclose(probe);
    c = (stdio_ctx *)ALX_MALLOC(sizeof *c);
    if (!c) return ALX_E_NOMEM;
    memset(c, 0, sizeof *c);
    c->path = (char *)ALX_MALLOC(n + 1);
    if (!c->path) {
        ALX_FREE(c);
        return ALX_E_NOMEM;
    }
    memcpy(c->path, path, n + 1);
    io->ctx = c;
    io->read_at = stdio_read_at;
    io->close = stdio_close;
    return ALX_OK;
}
