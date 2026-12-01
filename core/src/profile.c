/* Built-in display profiles. Colours approximate how each panel actually
 * looks (e-paper "white" is light grey; Spectra colours are muted), so the
 * simulator gives a realistic impression. SPDX-License-Identifier: MIT */
#include "alx/profile.h"

#include <string.h>

/* Spectra 6 (e.g. 7.3" 800x480 used in portrait): black, white, red,
 * yellow, blue, green. No partial refresh; a full refresh takes ~15 s. */
static const alx_display_profile spectra6 = {
    "spectra6",
    "E Ink Spectra 6, 7.3\" 480x800, 6 colours, full refresh only (~15 s)",
    480, 800, 127, "sans-m.alf",
    {6, {{28, 30, 34}, {226, 226, 218}, {170, 32, 30}, {230, 205, 60}, {40, 80, 160}, {40, 100, 60}}},
    /* paper ink muted link heading rule accent sel_bg sel_fg */
    {{1, 0, 0, 4, 2, 0, 2, 0, 1}},
    15000, 0,
};

/* Kaleido 3 (colour filter over greyscale e-ink), approximated at 150 ppi:
 * 8 greys plus muted colours; fast partial refresh. */
static const alx_display_profile kaleido3 = {
    "kaleido3",
    "E Ink Kaleido 3, 7.8\" shown at 702x936, greys + muted colour, ~1 s full / 0.3 s partial",
    702, 936, 150, "sans-m.alf",
    {14, {{30, 30, 32}, {62, 62, 63}, {95, 95, 95}, {127, 127, 126}, {160, 159, 157}, {192, 191, 188},
          {214, 213, 209}, {232, 231, 226}, {150, 85, 80}, {85, 110, 150}, {95, 130, 95}, {175, 160, 90},
          {120, 95, 130}, {160, 120, 90}}},
    {{7, 0, 3, 9, 8, 4, 8, 0, 7}},
    1000, 300,
};

/* 4.2" 400x300 four-level greyscale panel (used in portrait), fast partial
 * refresh. Smaller font set. */
static const alx_display_profile mono4 = {
    "mono4",
    "4.2\" greyscale e-paper 300x400, 4 levels, ~2 s full / 0.4 s partial",
    300, 400, 120, "sans-s.alf",
    {4, {{25, 25, 25}, {100, 100, 100}, {170, 170, 168}, {232, 232, 226}}},
    {{3, 0, 1, 0, 0, 1, 0, 0, 3}},
    2000, 400,
};

/* Ideal reflective colour LCD / development view: instant refresh. */
static const alx_display_profile lcd = {
    "lcd",
    "Development view: 480x800, 16 colours, instant refresh",
    480, 800, 127, "sans-m.alf",
    {16, {{255, 255, 255}, {20, 20, 20}, {110, 110, 110}, {200, 200, 200}, {30, 80, 180}, {150, 30, 30},
          {20, 110, 50}, {200, 160, 20}, {235, 240, 250}, {60, 60, 60}, {160, 160, 160}, {225, 225, 225},
          {90, 40, 140}, {0, 120, 140}, {230, 120, 20}, {250, 235, 235}}},
    {{0, 1, 2, 4, 5, 10, 5, 4, 0}},
    0, 0,
};

static const alx_display_profile *const profiles[] = {&spectra6, &kaleido3, &mono4, &lcd, NULL};

const alx_display_profile *const *alx_display_profiles(void) { return profiles; }

const alx_display_profile *alx_display_profile_find(const char *name) {
    int i;
    for (i = 0; profiles[i]; i++)
        if (strcmp(profiles[i]->name, name) == 0) return profiles[i];
    return NULL;
}
