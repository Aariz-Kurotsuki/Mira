#ifndef MIRA_LIVE_H
#define MIRA_LIVE_H

#include "core/mira.h"

#include <stddef.h>
#include <stdint.h>

/* Cell geometry in pixels at scale 1. */
#define MIRA_CELL_W 6
#define MIRA_CELL_H 9
#define MIRA_GLYPH_W 5
#define MIRA_GLYPH_H 7

#define MIRA_LIVE_MAX_SCENES 8
#define MIRA_LIVE_MAX_COLORS 16

typedef struct {
    const char *id;
    const char *name;
    const char *description;
} MiraSceneInfo;

typedef struct {
    char ch;            /* 0 or ' ' means empty */
    unsigned char fg;   /* 0 = background, 1..ncolors-1 = palette ramp */
} MiraCell;

typedef struct {
    int cols, rows;
    MiraCell *cur;
    MiraCell *prev;
} MiraGrid;

typedef struct {
    int x, y, w, h;     /* pixel rectangle */
} MiraDamage;

typedef struct {
    int scene;
    int scheme;         /* MiraLiveScheme; scenes with two tones adapt to mono */
    uint32_t seed;
    uint32_t rng;
    double t;
    /* shooting star (stars scene) */
    int shoot_active;
    int shoot_serial;
    double shoot_t0;
    double shoot_x, shoot_y, shoot_vx, shoot_vy;
    double shoot_life;
    double next_shoot;
} MiraLiveState;

typedef struct {
    uint32_t colors[MIRA_LIVE_MAX_COLORS]; /* 0 = background (0xRRGGBB) */
    int ncolors;
} MiraLiveColors;

/* Colour schemes: theme colours from the palette, or a high-contrast black & white look. */
typedef enum {
    MIRA_LIVE_SCHEME_AUTO = 0,
    MIRA_LIVE_SCHEME_MONO = 1
} MiraLiveScheme;

/* Scenes */
int mira_live_scene_count(void);
const MiraSceneInfo *mira_live_scene_info(int index);
int mira_live_scene_index(const char *id); /* -1 when unknown */
void mira_live_init(MiraLiveState *st, int scene, uint32_t seed);
void mira_live_step(MiraLiveState *st, double dt);
void mira_live_draw(const MiraLiveState *st, MiraGrid *grid);

/* Palette -> scene colour ramp */
void mira_live_colors_from_palette(const MiraPalette *p, MiraLiveColors *out);
void mira_live_colors_default(MiraLiveColors *out);
/* Scheme-aware colour ramp: AUTO uses the palette, MONO builds a black & white ramp
 * (palette may be NULL; u32 black/white are accepted for custom tints). */
void mira_live_colors_for_scheme(const MiraPalette *p, int scheme, MiraLiveColors *out);
void mira_live_colors_mono(uint32_t bg, uint32_t fg, MiraLiveColors *out);

/* Grid */
int mira_grid_init(MiraGrid *g, int cols, int rows);
void mira_grid_free(MiraGrid *g);
void mira_grid_clear(MiraGrid *g);
void mira_grid_sync(MiraGrid *g); /* prev = cur */

/* Glyphs (own 5x7 bitmaps) */
const uint8_t *mira_glyph_rows(char ch);
char mira_glyph_pick(const char *set, unsigned index);

/* Renderer: XRGB8888 with alpha byte 0xFF (also valid as little-endian RGBA).
 * `dst` holds stride*rows*MIRA_CELL_H pixels; stride is in pixels (>= cols*MIRA_CELL_W). */
void mira_render_prepare(const MiraLiveColors *c);
void mira_render_full(const MiraGrid *g, const MiraLiveColors *c, uint32_t *dst, int stride);
int mira_render_dirty(MiraGrid *g, const MiraLiveColors *c, uint32_t *dst, int stride,
                      MiraDamage *out, int max_damage);
/* Dirty render against an explicit snapshot of the cell grid (e.g. the contents
 * of one of two alternating buffers). Does not modify g->prev. */
int mira_render_dirty_against(const MiraGrid *g, const MiraCell *base,
                              const MiraLiveColors *c, uint32_t *dst, int stride,
                              MiraDamage *out, int max_damage);

/* Wayland layer-shell background runner (wayland.c).
 * Connects to $WAYLAND_DISPLAY, draws the scene on the background layer,
 * writes the pidfile and status JSON, and returns 0 on a clean signal exit.
 * scene is an index from mira_live_scene_index(); scheme is a MiraLiveScheme. */
int mira_live_wayland_run(int scene, int fps, int scheme);

#endif
