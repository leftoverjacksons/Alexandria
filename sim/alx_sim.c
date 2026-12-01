/*
 * alx-sim - desktop simulator for the Alexandria reader.
 *
 *   alx-sim PACK [--fonts DIR] [--profile NAME] [--scale N] [--article TITLE]
 *                [--refresh-scale F] [--scroll-lines N]
 *   alx-sim PACK --headless --events "r+1 p r+3 b m shot:name ..." --shots DIR
 *
 * Headless events: r+N / r-N rotate, p press, b back, m menu,
 * type:abc (type on a fresh search wheel), results (rotate to the results
 * mark; follow with p), shot:NAME (write NAME.png and print the UI state).
 *
 * Input mapping (one rotary control with push; DESIGN.md §9):
 *   mouse wheel / arrow keys / j k     ROTATE
 *   left click (< 0.6 s) / Enter       PRESS
 *   left hold 0.6-2.5 s / right click / Backspace / Esc    BACK
 *   left hold > 2.5 s / middle click / Tab / m             MENU
 *   F5 toggle e-paper refresh emulation, F12 screenshot, q quit
 *
 * The e-paper emulation delays each update by the profile's refresh time and
 * flashes on full refreshes, so navigation can be judged at realistic speed.
 *
 * SPDX-License-Identifier: MIT
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "alx/alx.h"
#include "alx/profile.h"
#include "alx/ui.h"
#include "png.h"

#ifndef ALX_SIM_HEADLESS_ONLY
#include <SDL.h>
#endif

#define LONG_PRESS_MS 600
#define MENU_PRESS_MS 2500

typedef struct {
    const char *pack_path, *fonts_dir, *profile, *article, *events, *shots;
    int scale, headless, scroll_lines;
    double refresh_scale;
} options;

static int parse_events(alx_ui *ui, alx_fb *fb, const char *script, const char *dir) {
    char tok[128];
    const char *p = script;
    int n, shot = 0, cur = 0; /* cur: wheel position, assuming a fresh search screen starts at 'a' */
    while (sscanf(p, "%127s%n", tok, &n) == 1) {
        alx_event ev = {ALX_EV_PRESS, 0};
        int is_event = 1;
        p += n;
        if (tok[0] == 'r' && (tok[1] == '+' || tok[1] == '-' || (tok[1] >= '0' && tok[1] <= '9'))) {
            ev.type = ALX_EV_ROTATE;
            ev.delta = atoi(tok + 1);
        } else if (!strcmp(tok, "p")) ev.type = ALX_EV_PRESS;
        else if (!strcmp(tok, "b")) ev.type = ALX_EV_BACK;
        else if (!strcmp(tok, "m")) ev.type = ALX_EV_MENU;
        else if (!strncmp(tok, "type:", 5)) {
            /* Type a query on the search wheel: rotate to each letter and press. */
            const char *s = tok + 5;
            static const char wheel[] = "abcdefghijklmnopqrstuvwxyz0123456789_";
            is_event = 0;
            for (; *s; s++) {
                const char *w = strchr(wheel, *s == ' ' ? '_' : *s);
                int target;
                if (!w) continue;
                target = (int)(w - wheel);
                if (target != cur) {
                    alx_event r = {ALX_EV_ROTATE, target - cur};
                    alx_ui_handle(ui, r);
                    cur = target;
                }
                {
                    alx_event pr = {ALX_EV_PRESS, 0};
                    alx_ui_handle(ui, pr);
                }
            }
        } else if (!strcmp(tok, "results")) {
            /* Rotate from the last typed letter to the results mark (press separately). */
            alx_event r = {ALX_EV_ROTATE, 38 - cur};
            alx_ui_handle(ui, r);
            cur = 38;
            is_event = 0;
        } else if (!strncmp(tok, "shot:", 5)) {
            char path[1024];
            is_event = 0;
            alx_ui_render(ui);
            snprintf(path, sizeof path, "%s/%s.png", dir, tok + 5);
            if (png_write_fb(path, fb, 1)) {
                fprintf(stderr, "cannot write %s\n", path);
                return 1;
            }
            printf("%-24s %s\n", tok + 5, alx_ui_state(ui));
            shot++;
        } else {
            fprintf(stderr, "unknown event '%s'\n", tok);
            return 1;
        }
        if (is_event) alx_ui_handle(ui, ev);
    }
    if (!shot) printf("%s\n", alx_ui_state(ui));
    return 0;
}

#ifndef ALX_SIM_HEADLESS_ONLY
static void present(SDL_Renderer *r, SDL_Texture *tex, const alx_fb *fb, int invert, int solid) {
    void *pixels;
    int pitch, x, y;
    if (SDL_LockTexture(tex, NULL, &pixels, &pitch) != 0) return;
    for (y = 0; y < fb->height; y++) {
        uint8_t *row = (uint8_t *)pixels + (size_t)y * (size_t)pitch;
        const uint8_t *src = fb->pixels + (size_t)y * fb->width;
        for (x = 0; x < fb->width; x++) {
            alx_rgb c = fb->palette->colors[src[x] % fb->palette->count];
            if (solid == 1) c = fb->palette->colors[alx_palette_nearest(fb->palette, (alx_rgb){0, 0, 0})];
            if (solid == 2) c = fb->palette->colors[alx_palette_nearest(fb->palette, (alx_rgb){255, 255, 255})];
            if (invert) { c.r = (uint8_t)(255 - c.r); c.g = (uint8_t)(255 - c.g); c.b = (uint8_t)(255 - c.b); }
            row[3 * x] = c.r;
            row[3 * x + 1] = c.g;
            row[3 * x + 2] = c.b;
        }
    }
    SDL_UnlockTexture(tex);
    SDL_RenderClear(r);
    SDL_RenderCopy(r, tex, NULL, NULL);
    SDL_RenderPresent(r);
}

/* Show an update the way the panel would: partial updates appear after a
 * delay; full refreshes flash (inverse, black, white, image). */
static void epaper_update(SDL_Renderer *r, SDL_Texture *tex, const alx_fb *fb, const alx_display_profile *prof,
                          alx_refresh kind, double scale, int enabled) {
    uint32_t full = (uint32_t)(prof->full_refresh_ms * scale), part = (uint32_t)(prof->partial_refresh_ms * scale);
    if (!enabled || (kind == ALX_REFRESH_PARTIAL && prof->partial_refresh_ms > 0)) {
        if (enabled && part) SDL_Delay(part);
        present(r, tex, fb, 0, 0);
        return;
    }
    if (full == 0) {
        present(r, tex, fb, 0, 0);
        return;
    }
    present(r, tex, fb, 1, 0);
    SDL_Delay(full / 4);
    present(r, tex, fb, 0, 1);
    SDL_Delay(full / 4);
    present(r, tex, fb, 0, 2);
    SDL_Delay(full / 4);
    present(r, tex, fb, 0, 0);
    SDL_Delay(full / 4);
}
#endif

int main(int argc, char **argv) {
    options o;
    alx_pack *pack;
    alx_fontset *fs;
    const alx_display_profile *prof;
    alx_fb fb;
    alx_ui *ui;
    alx_ui_config cfg;
    char path[1024];
    alx_status st;
    int i, rc = 0;

    memset(&o, 0, sizeof o);
    o.fonts_dir = "assets/fonts";
    o.profile = "spectra6";
    o.scale = 1;
    o.refresh_scale = 1.0;
    o.scroll_lines = -1;
    for (i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--headless")) o.headless = 1;
        else if (!strcmp(a, "--fonts") && v) o.fonts_dir = argv[++i];
        else if (!strcmp(a, "--profile") && v) o.profile = argv[++i];
        else if (!strcmp(a, "--scale") && v) o.scale = atoi(argv[++i]);
        else if (!strcmp(a, "--article") && v) o.article = argv[++i];
        else if (!strcmp(a, "--events") && v) o.events = argv[++i];
        else if (!strcmp(a, "--shots") && v) o.shots = argv[++i];
        else if (!strcmp(a, "--refresh-scale") && v) o.refresh_scale = atof(argv[++i]);
        else if (!strcmp(a, "--scroll-lines") && v) o.scroll_lines = atoi(argv[++i]);
        else if (!strcmp(a, "--list-profiles")) {
            const alx_display_profile *const *ps = alx_display_profiles();
            for (; *ps; ps++) printf("%-10s %s\n", (*ps)->name, (*ps)->description);
            return 0;
        } else if (a[0] != '-' && !o.pack_path) o.pack_path = a;
        else {
            fprintf(stderr, "alx-sim: unknown argument %s (see the header of sim/alx_sim.c)\n", a);
            return 2;
        }
    }
    if (!o.pack_path) {
        fprintf(stderr, "usage: alx-sim PACK [--profile NAME] [--scale N] [--headless --events ...]\n");
        return 2;
    }
    prof = alx_display_profile_find(o.profile);
    if (!prof) {
        fprintf(stderr, "alx-sim: unknown profile %s (try --list-profiles)\n", o.profile);
        return 2;
    }
    if ((st = alx_pack_open_file(&pack, o.pack_path))) {
        fprintf(stderr, "alx-sim: %s: %s\n", o.pack_path, alx_status_str(st));
        return 1;
    }
    snprintf(path, sizeof path, "%s/%s", o.fonts_dir, prof->font_file);
    if ((st = alx_fontset_load_file(&fs, path))) {
        fprintf(stderr, "alx-sim: %s: %s\n", path, alx_status_str(st));
        return 1;
    }
    if (alx_fb_init(&fb, prof->width, prof->height, &prof->palette)) return 1;
    memset(&cfg, 0, sizeof cfg);
    cfg.pack = pack;
    cfg.fonts = fs;
    cfg.fb = &fb;
    cfg.theme = &prof->theme;
    cfg.ppi = prof->ppi;
    cfg.rng_seed = 1;
    cfg.scroll_lines = o.scroll_lines >= 0 ? o.scroll_lines : (prof->full_refresh_ms == 0 ? 3 : 0);
    if ((st = alx_ui_create(&ui, &cfg))) return 1;
    if (o.article) {
        alx_search_hit hit;
        size_t n;
        if (o.article[0] == '#') alx_ui_open_article(ui, (uint32_t)atoi(o.article + 1));
        else if (alx_search(pack, o.article, 0, &hit, 1, &n) == ALX_OK && n) alx_ui_open_article(ui, hit.article_id);
    }

    if (o.headless) {
        rc = parse_events(ui, &fb, o.events ? o.events : "", o.shots ? o.shots : ".");
    } else {
#ifdef ALX_SIM_HEADLESS_ONLY
        fprintf(stderr, "alx-sim: built without SDL; use --headless\n");
        rc = 2;
#else
        SDL_Window *win;
        SDL_Renderer *ren;
        SDL_Texture *tex;
        SDL_Event e;
        int running = 1, epaper = 1, shot_n = 0;
        uint32_t down_at = 0;
        char wtitle[128];
        if (SDL_Init(SDL_INIT_VIDEO) != 0) {
            fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
            return 1;
        }
        snprintf(wtitle, sizeof wtitle, "Alexandria simulator - %s", prof->name);
        win = SDL_CreateWindow(wtitle, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, fb.width * o.scale,
                               fb.height * o.scale, 0);
        ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
        tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, fb.width, fb.height)
                  : NULL;
        if (!tex) {
            fprintf(stderr, "SDL: %s\n", SDL_GetError());
            return 1;
        }
        printf("%s\n%s\n", prof->description,
               "wheel/arrows: rotate | click/Enter: press | hold or right-click/Backspace: back | "
               "long hold or middle-click/Tab: menu | F5: e-paper emulation | F12: screenshot | q: quit");
        alx_ui_render(ui);
        epaper_update(ren, tex, &fb, prof, ALX_REFRESH_FULL, o.refresh_scale, epaper);
        while (running && SDL_WaitEvent(&e)) {
            alx_event ev;
            int have = 0;
            ev.delta = 0;
            switch (e.type) {
            case SDL_QUIT: running = 0; break;
            case SDL_MOUSEWHEEL:
                ev.type = ALX_EV_ROTATE;
                ev.delta = e.wheel.y > 0 ? -1 : (e.wheel.y < 0 ? 1 : 0);
                have = ev.delta != 0;
                break;
            case SDL_MOUSEBUTTONDOWN:
                if (e.button.button == SDL_BUTTON_LEFT) down_at = SDL_GetTicks();
                break;
            case SDL_MOUSEBUTTONUP:
                if (e.button.button == SDL_BUTTON_LEFT) {
                    uint32_t held = SDL_GetTicks() - down_at;
                    ev.type = held >= MENU_PRESS_MS ? ALX_EV_MENU : held >= LONG_PRESS_MS ? ALX_EV_BACK : ALX_EV_PRESS;
                    have = 1;
                } else if (e.button.button == SDL_BUTTON_RIGHT) {
                    ev.type = ALX_EV_BACK;
                    have = 1;
                } else if (e.button.button == SDL_BUTTON_MIDDLE) {
                    ev.type = ALX_EV_MENU;
                    have = 1;
                }
                break;
            case SDL_KEYDOWN:
                have = 1;
                switch (e.key.keysym.sym) {
                case SDLK_DOWN: case SDLK_RIGHT: case SDLK_j: ev.type = ALX_EV_ROTATE; ev.delta = 1; break;
                case SDLK_UP: case SDLK_LEFT: case SDLK_k: ev.type = ALX_EV_ROTATE; ev.delta = -1; break;
                case SDLK_RETURN: case SDLK_SPACE: ev.type = ALX_EV_PRESS; break;
                case SDLK_BACKSPACE: case SDLK_ESCAPE: ev.type = ALX_EV_BACK; break;
                case SDLK_TAB: case SDLK_m: ev.type = ALX_EV_MENU; break;
                case SDLK_q: running = 0; have = 0; break;
                case SDLK_F5:
                    epaper = !epaper;
                    printf("e-paper emulation %s\n", epaper ? "on" : "off");
                    have = 0;
                    break;
                case SDLK_F12: {
                    char sp[64];
                    snprintf(sp, sizeof sp, "alx-sim-%03d.png", shot_n++);
                    if (!png_write_fb(sp, &fb, 1)) printf("saved %s\n", sp);
                    have = 0;
                    break;
                }
                default: have = 0; break;
                }
                break;
            default: break;
            }
            if (have) {
                alx_refresh rf = alx_ui_handle(ui, ev);
                if (rf != ALX_REFRESH_NONE) {
                    alx_ui_render(ui);
                    epaper_update(ren, tex, &fb, prof, rf, o.refresh_scale, epaper);
                    SDL_FlushEvent(SDL_MOUSEWHEEL); /* input during a refresh is dropped, as on a slow panel */
                }
                printf("%s\n", alx_ui_state(ui));
                fflush(stdout);
            }
        }
        SDL_DestroyTexture(tex);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_Quit();
#endif
    }
    alx_ui_destroy(ui);
    alx_fb_free(&fb);
    alx_fontset_free(fs);
    alx_pack_close(pack);
    return rc;
}
