/* Minimal PNG writer (RGB8, stored deflate blocks; no zlib needed). MIT. */
#ifndef ALX_TOOLS_PNG_H
#define ALX_TOOLS_PNG_H
#include "alx/gfx.h"
/* Write the framebuffer, converting palette indices to RGB. Returns 0 on success. */
int png_write_fb(const char *path, const alx_fb *fb, int scale);
#endif
