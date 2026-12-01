/*
 * Alexandria core - the reader user interface (DESIGN.md §9).
 *
 * A platform-independent state machine driven by four logical inputs from a
 * single rotary control. Each platform (simulator, Android, firmware) feeds it
 * events and presents the framebuffer it draws into.
 *
 *   ROTATE ±n  move selection / turn pages / pick letters
 *   PRESS      select, follow link, enter link mode
 *   BACK       (long press) back / delete / leave mode
 *   MENU       (very long press) menu overlay
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef ALX_UI_H
#define ALX_UI_H

#include "alx/layout.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    ALX_EV_ROTATE = 1,
    ALX_EV_PRESS,
    ALX_EV_BACK,
    ALX_EV_MENU
} alx_event_type;

typedef struct {
    alx_event_type type;
    int delta; /* ROTATE: detents, positive = clockwise */
} alx_event;

typedef enum {
    ALX_REFRESH_NONE = 0,
    ALX_REFRESH_PARTIAL, /* small change: selection, typing */
    ALX_REFRESH_FULL     /* new screen or page */
} alx_refresh;

typedef struct {
    alx_pack *pack;
    const alx_fontset *fonts;
    alx_fb *fb;
    const alx_theme *theme;
    uint16_t ppi;          /* for spacing */
    uint32_t rng_seed;     /* for "random article" */
    int scroll_lines;      /* 0 = one detent turns a page (e-paper); n = scroll n lines */
} alx_ui_config;

typedef struct alx_ui alx_ui;

alx_status alx_ui_create(alx_ui **out, const alx_ui_config *cfg);
void alx_ui_destroy(alx_ui *ui);

/* Process one input event. Returns how the display should be updated
 * (the caller then calls alx_ui_render unless NONE). */
alx_refresh alx_ui_handle(alx_ui *ui, alx_event ev);
/* Draw the current screen into the framebuffer. */
void alx_ui_render(alx_ui *ui);

/* Open an article directly (e.g. from a command line). */
alx_status alx_ui_open_article(alx_ui *ui, uint32_t article_id);

/* Short machine-readable state, e.g. "article id=64674 page=2/41 link=-1",
 * for tests and logging. */
const char *alx_ui_state(alx_ui *ui);

#ifdef __cplusplus
}
#endif

#endif
