/*
 * Alexandria core - display profiles: resolution, palette, theme and refresh
 * behaviour of candidate displays (DESIGN.md §11). The simulator and the
 * snapshot renderer use these to emulate each panel.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ALX_PROFILE_H
#define ALX_PROFILE_H

#include "alx/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char *name;
    const char *description;
    uint16_t width, height;      /* pixels, portrait */
    uint16_t ppi;
    const char *font_file;       /* recommended font set (assets/fonts/) */
    alx_palette palette;
    alx_theme theme;
    uint16_t full_refresh_ms;    /* full-screen update time */
    uint16_t partial_refresh_ms; /* 0 = no partial refresh: every update is full */
} alx_display_profile;

/* NULL-terminated list of built-in profiles. */
const alx_display_profile *const *alx_display_profiles(void);
const alx_display_profile *alx_display_profile_find(const char *name);

#ifdef __cplusplus
}
#endif

#endif
