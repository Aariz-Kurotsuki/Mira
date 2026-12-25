#include "live/live.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MIRA_ASPECT_REF (16.0 / 9.0)
#define MIRA_TAU 6.28318530717958647692

static const MiraSceneInfo mira_scenes[] = {
    { "tide",   "Glyph Tide",      "Drifting two-tone ASCII waves" },
    { "aurora", "Aurora Curtains", "Drifting ribbons of glyph light" },
    { "stars",  "Star Drift",      "Parallax stars and shooting stars" },
    { "pulse",  "Ripple Pulse",    "Slow rings echoing from the center" },
    { "kyoto",  "Torii Dusk",      "Vermilion shrine gate under a moonlit sky" },
    { "neon",   "Neon Rain",       "Rain drifting over a lit city skyline" },
    { "orbit",  "Ringed Giant",    "A banded planet and tilted rings in slow orbit" }
};

#define MIRA_SCENE_COUNT ((int)(sizeof(mira_scenes) / sizeof(mira_scenes[0])))

int mira_live_scene_count(void) {
    return MIRA_SCENE_COUNT;
}

const MiraSceneInfo *mira_live_scene_info(int index) {
    if (index < 0 || index >= MIRA_SCENE_COUNT) return NULL;
    return &mira_scenes[index];
}

int mira_live_scene_index(const char *id) {
    if (!id) return -1;
    for (int i = 0; i < MIRA_SCENE_COUNT; i++) {
        if (strcmp(mira_scenes[i].id, id) == 0) return i;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Palette ramp                                                        */
/* ------------------------------------------------------------------ */

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int parse_hex(const char *s, uint32_t *out) {
    if (!s || !out) return 0;
    if (s[0] == '#') s++;
    uint32_t v = 0;
    for (int i = 0; i < 6; i++) {
        int n = hex_nibble(s[i]);
        if (n < 0) return 0;
        v = (v << 4) | (uint32_t)n;
    }
    if (s[6] != '\0') return 0;
    *out = v;
    return 1;
}

static uint32_t parse_or(const char *s, uint32_t fallback) {
    uint32_t v = 0;
    if (parse_hex(s, &v)) return v;
    return fallback;
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    uint32_t ar = (a >> 16) & 0xffu, ag = (a >> 8) & 0xffu, ab = a & 0xffu;
    uint32_t br = (b >> 16) & 0xffu, bg = (b >> 8) & 0xffu, bb = b & 0xffu;
    uint32_t rr = (uint32_t)((double)ar + ((double)br - (double)ar) * t + 0.5);
    uint32_t rg = (uint32_t)((double)ag + ((double)bg - (double)ag) * t + 0.5);
    uint32_t rb = (uint32_t)((double)ab + ((double)bb - (double)ab) * t + 0.5);
    return (rr << 16) | (rg << 8) | rb;
}

void mira_live_colors_from_palette(const MiraPalette *p, MiraLiveColors *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->ncolors = MIRA_LIVE_MAX_COLORS;

    const uint32_t bg_def = 0x0b0f19u;
    uint32_t bg = p ? parse_or(p->background, bg_def) : bg_def;

    uint32_t fg = p ? parse_or(p->foreground, 0xe6edf7u) : 0xe6edf7u;
    uint32_t accent = p ? parse_or(p->accent, 0x6ea8ffu) : 0x6ea8ffu;
    uint32_t cyan = p ? parse_or(p->cyan, 0x5ee1e6u) : 0x5ee1e6u;
    uint32_t blue = p ? parse_or(p->blue, 0x5b8cffu) : 0x5b8cffu;
    uint32_t magenta = p ? parse_or(p->magenta, 0xd87bffu) : 0xd87bffu;
    uint32_t yellow = p ? parse_or(p->yellow, 0xf2d16bu) : 0xf2d16bu;
    uint32_t green = p ? parse_or(p->green, 0x7ee787u) : 0x7ee787u;
    uint32_t orange = p ? parse_or(p->orange, 0xffab70u) : 0xffab70u;
    uint32_t red = p ? parse_or(p->red, 0xff6b81u) : 0xff6b81u;

    /* Pure black backdrop and deep hue-tinted shadow steps keep dark areas
     * black/deep instead of washed-out theme background grey. */
    (void)bg;
    out->colors[0] = 0x000000u;
    out->colors[1] = mix_rgb(0x000000u, blue, 0.26);
    out->colors[2] = mix_rgb(0x000000u, blue, 0.50);
    out->colors[3] = fg;
    out->colors[4] = accent;
    out->colors[5] = cyan;
    out->colors[6] = blue;
    out->colors[7] = magenta;
    out->colors[8] = yellow;
    out->colors[9] = green;
    out->colors[10] = orange;
    out->colors[11] = red;
    out->colors[12] = mix_rgb(accent, 0xffffffu, 0.45);
    out->colors[13] = mix_rgb(cyan, 0xffffffu, 0.40);
    out->colors[14] = mix_rgb(magenta, 0xffffffu, 0.40);
    out->colors[15] = 0xf5f7fau;
}

void mira_live_colors_default(MiraLiveColors *out) {
    mira_live_colors_from_palette(NULL, out);
}

static uint32_t gray_rgb(uint32_t lum) {
    if (lum > 255u) lum = 255u;
    return (lum << 16) | (lum << 8) | lum;
}

static uint32_t rgb_luma(uint32_t c) {
    uint32_t r = (c >> 16) & 0xffu, g = (c >> 8) & 0xffu, b = c & 0xffu;
    return (r * 77u + g * 150u + b * 29u + 128u) >> 8;
}

void mira_live_colors_mono(uint32_t bg, uint32_t fg, MiraLiveColors *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    out->ncolors = MIRA_LIVE_MAX_COLORS;
    uint32_t bg_l = bg ? rgb_luma(bg & 0xffffffu) : 0u;
    uint32_t fg_l = fg ? rgb_luma(fg & 0xffffffu) : 255u;
    if (bg_l > 28u) bg_l = 28u;
    if (fg_l < 232u) fg_l = 232u;
    if (fg_l <= bg_l + 32u) fg_l = 255u;
    out->colors[0] = gray_rgb(bg_l);
    int steps = MIRA_LIVE_MAX_COLORS - 1;
    for (int i = 1; i < MIRA_LIVE_MAX_COLORS; i++) {
        uint32_t lum = (uint32_t)((double)bg_l +
            ((double)fg_l - (double)bg_l) * ((double)i / (double)steps) + 0.5);
        out->colors[i] = gray_rgb(lum);
    }
}

void mira_live_colors_for_scheme(const MiraPalette *p, int scheme, MiraLiveColors *out) {
    if (!out) return;
    if (scheme == MIRA_LIVE_SCHEME_MONO) {
        mira_live_colors_mono(0u, 0u, out);
        return;
    }
    if (p) mira_live_colors_from_palette(p, out);
    else mira_live_colors_default(out);
}

/* ------------------------------------------------------------------ */
/* Deterministic helpers                                               */
/* ------------------------------------------------------------------ */

static uint32_t rng_next(MiraLiveState *st) {
    uint32_t x = st->rng;
    if (x == 0u) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    st->rng = x ? x : 0x9e3779b9u;
    return st->rng;
}

static uint32_t hash_u32(uint32_t a, uint32_t b, uint32_t seed) {
    uint32_t h = seed ^ (a * 0x9e3779b1u) ^ (b * 0x85ebca77u);
    h ^= h >> 16;
    h *= 0x7feb352du;
    h ^= h >> 15;
    h *= 0x846ca68bu;
    h ^= h >> 16;
    return h;
}

static double hash_unit(uint32_t h) {
    return (double)(h >> 8) * (1.0 / 16777216.0);
}

/* Floor without a libm call for the moderate range used by the scenes. */
static double fast_floor(double v) {
    double f = (double)(long long)v;
    return f > v ? f - 1.0 : f;
}

#define MIRA_STAR_TILE_W 512
#define MIRA_STAR_TILE_H 128

typedef struct {
    int valid;
    int cols, rows;
    uint32_t seed;
    double aspect;
    uint32_t *hash;
    double *dist;
    double *xcol, *yrow;
    double *sin_x7, *cos_x7;
    double *sin_x20, *cos_x20;
    double *sin_x31, *cos_x31;
    double *sin_x63, *cos_x63;
    double *sin_x15, *cos_x15;
    double *w_sin_x1, *w_cos_x1, *w_sin_x2, *w_cos_x2;
    double *w_sin_r1, *w_cos_r1, *w_sin_r2, *w_cos_r2;
    int w_sw, w_sh, w_c0, w_r0;
    uint32_t *stars;
    MiraCell *base;      /* static art for detailed scenes */
    float *cellf1;       /* scene-specific per-cell data */
} SceneCache;

static SceneCache g_scene_cache[MIRA_LIVE_MAX_SCENES];

static void scene_cache_free(SceneCache *sc) {
    if (!sc) return;
    free(sc->hash);
    free(sc->dist);
    free(sc->xcol);
    free(sc->yrow);
    free(sc->sin_x7);
    free(sc->cos_x7);
    free(sc->sin_x20);
    free(sc->cos_x20);
    free(sc->sin_x31);
    free(sc->cos_x31);
    free(sc->sin_x63);
    free(sc->cos_x63);
    free(sc->sin_x15);
    free(sc->cos_x15);
    free(sc->w_sin_x1); free(sc->w_cos_x1);
    free(sc->w_sin_x2); free(sc->w_cos_x2);
    free(sc->w_sin_r1); free(sc->w_cos_r1);
    free(sc->w_sin_r2); free(sc->w_cos_r2);
    free(sc->stars);
    free(sc->base);
    free(sc->cellf1);
    memset(sc, 0, sizeof(*sc));
}

static void build_scene_base(int scene, SceneCache *sc, int cols, int rows,
                             double aspect, uint32_t seed);

static SceneCache *scene_cache_get(int scene, uint32_t seed, int cols, int rows, double aspect) {
    if (scene < 0 || scene >= MIRA_SCENE_COUNT || cols < 1 || rows < 1 || cols > 4096 || rows > 4096) return NULL;
    SceneCache *sc = &g_scene_cache[scene];
    if (sc->valid && sc->cols == cols && sc->rows == rows && sc->seed == seed) return sc;

    scene_cache_free(sc);
    size_t n = (size_t)cols * (size_t)rows;
    size_t cn = (size_t)cols;
    size_t rn = (size_t)rows;
    int need_dist = (scene == 3);
    int need_stars = (scene == 2);
    int need_wave = (scene == 0);
    int need_base = (scene >= 4);
    int need_orbit = (scene == 6);

    sc->hash = (uint32_t *)malloc(n * sizeof(uint32_t));
    sc->xcol = (double *)malloc(cn * sizeof(double));
    sc->yrow = (double *)malloc(rn * sizeof(double));
    sc->sin_x7 = (double *)malloc(cn * sizeof(double));
    sc->cos_x7 = (double *)malloc(cn * sizeof(double));
    sc->sin_x20 = (double *)malloc(cn * sizeof(double));
    sc->cos_x20 = (double *)malloc(cn * sizeof(double));
    sc->sin_x31 = (double *)malloc(cn * sizeof(double));
    sc->cos_x31 = (double *)malloc(cn * sizeof(double));
    sc->sin_x63 = (double *)malloc(cn * sizeof(double));
    sc->cos_x63 = (double *)malloc(cn * sizeof(double));
    sc->sin_x15 = (double *)malloc(cn * sizeof(double));
    sc->cos_x15 = (double *)malloc(cn * sizeof(double));
    if (need_dist) sc->dist = (double *)malloc(n * sizeof(double));
    if (need_base) sc->base = (MiraCell *)calloc(n, sizeof(MiraCell));
    if (need_orbit) sc->cellf1 = (float *)malloc(n * sizeof(float));
    if (need_stars) {
        size_t sn = 3u * (size_t)MIRA_STAR_TILE_H * (size_t)MIRA_STAR_TILE_W;
        sc->stars = (uint32_t *)malloc(sn * sizeof(uint32_t));
    }
    if (need_wave) {
        sc->w_sin_x1 = (double *)malloc(cn * sizeof(double));
        sc->w_cos_x1 = (double *)malloc(cn * sizeof(double));
        sc->w_sin_x2 = (double *)malloc(cn * sizeof(double));
        sc->w_cos_x2 = (double *)malloc(cn * sizeof(double));
        sc->w_sin_r1 = (double *)malloc(rn * sizeof(double));
        sc->w_cos_r1 = (double *)malloc(rn * sizeof(double));
        sc->w_sin_r2 = (double *)malloc(rn * sizeof(double));
        sc->w_cos_r2 = (double *)malloc(rn * sizeof(double));
    }
    if (!sc->hash || !sc->xcol || !sc->yrow ||
        !sc->sin_x7 || !sc->cos_x7 || !sc->sin_x20 || !sc->cos_x20 ||
        !sc->sin_x31 || !sc->cos_x31 || !sc->sin_x63 || !sc->cos_x63 ||
        !sc->sin_x15 || !sc->cos_x15 ||
        (need_dist && !sc->dist) || (need_stars && !sc->stars) ||
        (need_base && !sc->base) || (need_orbit && !sc->cellf1) ||
        (need_wave && (!sc->w_sin_x1 || !sc->w_cos_x1 || !sc->w_sin_x2 || !sc->w_cos_x2 ||
                       !sc->w_sin_r1 || !sc->w_cos_r1 || !sc->w_sin_r2 || !sc->w_cos_r2))) {
        scene_cache_free(sc);
        return NULL;
    }

    for (int col = 0; col < cols; col++) {
        double x = ((double)col + 0.5) / (double)cols * aspect;
        sc->xcol[col] = x;
        sc->sin_x7[col] = sin(x * 7.0);
        sc->cos_x7[col] = cos(x * 7.0);
        sc->sin_x20[col] = sin(x * 20.0);
        sc->cos_x20[col] = cos(x * 20.0);
        sc->sin_x31[col] = sin(x * 3.1);
        sc->cos_x31[col] = cos(x * 3.1);
        sc->sin_x63[col] = sin(x * 6.3);
        sc->cos_x63[col] = cos(x * 6.3);
        sc->sin_x15[col] = sin(x * 1.5);
        sc->cos_x15[col] = cos(x * 1.5);
    }
    for (int row = 0; row < rows; row++) {
        sc->yrow[row] = ((double)row + 0.5) / (double)rows;
    }
    double pcx = aspect * 0.5;
    double pcy = 0.5;
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        size_t base = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = base + (size_t)col;
            sc->hash[idx] = hash_u32((uint32_t)col, (uint32_t)row, seed);
            if (need_dist) {
                double x = sc->xcol[col];
                double dx = x - pcx;
                double dy = y - pcy;
                sc->dist[idx] = sqrt(dx * dx + dy * dy);
            }
        }
    }
    if (need_wave) {
        int sw = (int)((double)cols * 0.86 + 0.5);
        if (sw < 1) sw = 1;
        if (sw > cols) sw = cols;
        int sh = (int)((double)sw * (double)MIRA_CELL_W / (3.70 * (double)MIRA_CELL_H) + 0.5);
        if (sh < 1) sh = 1;
        if (sh > rows) sh = rows;
        int c0 = (cols - sw) / 2;
        int r0 = (int)((double)(rows - sh) * 0.65 + 0.5);
        if (r0 < 0) r0 = 0;
        if (r0 > rows - sh) r0 = rows - sh;
        sc->w_sw = sw;
        sc->w_sh = sh;
        sc->w_c0 = c0;
        sc->w_r0 = r0;
        for (int col = 0; col < sw; col++) {
            double u = ((double)col + 0.5) / (double)sw;
            double a1 = MIRA_TAU * 2.4 * u;
            double a2 = MIRA_TAU * 4.2 * u;
            sc->w_sin_x1[col] = sin(a1);
            sc->w_cos_x1[col] = cos(a1);
            sc->w_sin_x2[col] = sin(a2);
            sc->w_cos_x2[col] = cos(a2);
        }
        for (int row = 0; row < sh; row++) {
            double v = ((double)row + 0.5) / (double)sh;
            double p1 = MIRA_TAU * 0.30 * v;
            double p2 = -MIRA_TAU * 0.55 * v + 1.3;
            sc->w_sin_r1[row] = sin(p1);
            sc->w_cos_r1[row] = cos(p1);
            sc->w_sin_r2[row] = sin(p2);
            sc->w_cos_r2[row] = cos(p2);
        }
    }
    if (need_stars) {
        for (int layer = 0; layer < 3; layer++) {
            uint32_t lseed = seed + 0x9e37u * (uint32_t)(layer + 1);
            for (int ty = 0; ty < MIRA_STAR_TILE_H; ty++) {
                uint32_t *rowp = sc->stars +
                    ((size_t)layer * (size_t)MIRA_STAR_TILE_H + (size_t)ty) * (size_t)MIRA_STAR_TILE_W;
                for (int tx = 0; tx < MIRA_STAR_TILE_W; tx++) {
                    rowp[tx] = hash_u32((uint32_t)tx, (uint32_t)ty, lseed);
                }
            }
        }
    }
    if (need_base) build_scene_base(scene, sc, cols, rows, aspect, seed);
    sc->cols = cols;
    sc->rows = rows;
    sc->seed = seed;
    sc->aspect = aspect;
    sc->valid = 1;
    return sc;
}

static void put_cell(MiraGrid *g, int col, int row, char ch, unsigned char fg) {
    MiraCell *c = &g->cur[row * g->cols + col];
    c->ch = ch;
    c->fg = fg;
}

/* ------------------------------------------------------------------ */
/* Scenes                                                              */
/* ------------------------------------------------------------------ */

static void draw_tide(const MiraLiveState *st, MiraGrid *g, double aspect) {
    (void)aspect;
    const SceneCache *sc = &g_scene_cache[0];
    int sw = sc->w_sw, sh = sc->w_sh;
    if (sw < 1 || sh < 1 || sw > g->cols || sh > g->rows) return;
    int c0 = sc->w_c0, r0 = sc->w_r0;
    if (c0 < 0) c0 = 0;
    if (r0 < 0) r0 = 0;
    if (c0 + sw > g->cols) sw = g->cols - c0;
    if (r0 + sh > g->rows) sh = g->rows - r0;
    static const char wave_ramp[6] = { '.', ':', '-', '=', '+', '#' };
    unsigned char mid_fg = st->scheme == MIRA_LIVE_SCHEME_MONO ? 8 : 2;

    /* Seamless 2 s loop; positive spatial phase + positive time = leftward drift. */
    double phase = st->t;
    phase -= 2.0 * fast_floor(phase * 0.5);
    double wt = MIRA_TAU * phase * 0.5;
    double cwt0 = cos(wt), swt0 = sin(wt);
    double cwt1 = cos(2.0 * wt), swt1 = sin(2.0 * wt);

    for (int r = 0; r < sh; r++) {
        double v = ((double)r + 0.5) / (double)sh;
        double env = sin(MIRA_TAU * 0.5 * v);
        env *= env;
        const double sr1 = sc->w_sin_r1[r], cr1 = sc->w_cos_r1[r];
        const double sr2 = sc->w_sin_r2[r], cr2 = sc->w_cos_r2[r];
        size_t base = (size_t)(r0 + r) * (size_t)g->cols + (size_t)c0;
        for (int c = 0; c < sw; c++) {
            double sx1 = sc->w_sin_x1[c], cx1 = sc->w_cos_x1[c];
            double sx2 = sc->w_sin_x2[c], cx2 = sc->w_cos_x2[c];
            double sa1 = sx1 * cr1 + cx1 * sr1;
            double ca1 = cx1 * cr1 - sx1 * sr1;
            double term1 = sa1 * cwt0 + ca1 * swt0;
            double sa2 = sx2 * cr2 + cx2 * sr2;
            double ca2 = cx2 * cr2 - sx2 * sr2;
            double term2 = sa2 * cwt1 + ca2 * swt1;
            double raw = 0.66 * term1 + 0.34 * term2;
            double h = env * (0.56 + 0.44 * raw);
            if (h < 0.14) continue;
            int tier = h >= 0.87 ? 5 : h >= 0.69 ? 4 : h >= 0.55 ? 3
                     : h >= 0.41 ? 2 : h >= 0.28 ? 1 : 0;
            MiraCell *cell = &g->cur[base + (size_t)c];
            cell->ch = wave_ramp[tier];
            cell->fg = tier == 5 ? 15 : mid_fg;
        }
    }
}

static void draw_aurora(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const int cols = g->cols;
    const int rows = g->rows;
    const double t = st->t;
    static const char tier_glyph[5] = { '.', ':', '+', '|', '#' };
    static const unsigned char tier_fg[3][5] = {
        { 2, 6, 5, 13, 15 },
        { 2, 9, 9, 13, 15 },
        { 2, 7, 7, 14, 15 }
    };
    const SceneCache *sc = &g_scene_cache[1];
    const uint32_t *hash = sc->hash;
    const double *xcol = sc->xcol;
    const double *yrow = sc->yrow;
    const double *sx7 = sc->sin_x7, *cx7 = sc->cos_x7;
    const double *sx20 = sc->sin_x20, *cx20 = sc->cos_x20;
    double cx[3];
    for (int k = 0; k < 3; k++) {
        double kd = (double)k;
        cx[k] = aspect * (0.20 + 0.30 * kd)
              + aspect * 0.075 * sin(t * 0.19 + kd * 2.1)
              + 0.04 * sin(t * 0.47 + kd * 1.3);
    }
    double wave_s = sin(t * 0.6);
    double wave_c = cos(t * 0.6);

    for (int row = 0; row < rows; row++) {
        double y = yrow[row];
        /* Row-constant ribbon parameters (keeps the per-cell math to one sin). */
        double sway[3], halfw[3], drop[3], shimmer[3], fold_s[3], fold_c[3];
        for (int k = 0; k < 3; k++) {
            double kd = (double)k;
            sway[k] = cx[k]
                    + 0.055 * sin(y * 4.2 + t * 0.55 + kd * 1.9)
                    + 0.022 * sin(y * 9.5 - t * 0.85 + kd * 2.7);
            halfw[k] = 0.085 + 0.03 * sin(t * 0.21 + kd * 1.7) + 0.05 * y;
            drop[k] = 0.58 + 0.27 * sin(t * 0.16 + kd * 2.3);
            shimmer[k] = 0.84 + 0.16 * sin(t * 1.9 + y * 17.0 + kd * 1.3);
            double fold_phase = t * 1.15 + kd * 1.7 + 1.4 * sin(y * 5.0 + t * 0.4);
            fold_s[k] = sin(fold_phase);
            fold_c[k] = cos(fold_phase);
        }
        size_t base = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = base + (size_t)col;
            uint32_t h = hash[idx];
            double dith = hash_unit(h);
            double x = xcol[col];
            double dwave = 0.045 * (sx7[col] * wave_c + cx7[col] * wave_s);

            double best = 0.0;
            int best_k = -1;
            for (int k = 0; k < 3; k++) {
                double dk = drop[k] + dwave;
                if (y >= dk) continue;
                double dx = x - sway[k];
                if (dx < 0.0) dx = -dx;
                if (dx >= halfw[k]) continue;
                double across = 1.0 - dx / halfw[k];
                double fall = 1.0 - y / dk;
                double fold = 0.60 + 0.40 * (sx20[col] * fold_c[k] + cx20[col] * fold_s[k]);
                double intensity = (0.30 + 0.70 * across) * fall
                                 * (0.42 + 0.58 * fold) * shimmer[k] * 1.18;
                if (intensity > best) {
                    best = intensity;
                    best_k = k;
                }
            }

            if (best_k >= 0 && best > 0.05) {
                double qv = best * 4.4 + dith * 0.85;
                int tier = (int)qv;
                if (tier > 4) tier = 4;
                if (tier >= 1) {
                    char ch = tier_glyph[tier];
                    if (tier == 3 && ((h >> 7) & 3u) == 0u) ch = (h & 1u) ? '/' : '\\';
                    if (tier == 4 && ((h >> 9) & 7u) == 0u) ch = '*';
                    put_cell(g, col, row, ch, tier_fg[best_k][tier]);
                    continue;
                }
            }
            if (y < 0.55 && (h % 1000u) < 4u) {
                double phase = (double)((h >> 10) % 628u) * 0.01;
                double tw = sin(t * 0.8 + phase);
                if (tw > -0.1) {
                    put_cell(g, col, row, (h & 2u) ? '+' : '.', tw > 0.55 ? 3 : 2);
                }
            }
        }
    }
}

static void shoot_spawn(MiraLiveState *st, double aspect) {
    uint32_t r1 = rng_next(st);
    uint32_t r2 = rng_next(st);
    uint32_t r3 = rng_next(st);
    uint32_t r4 = rng_next(st);

    double dir_x = (r1 & 1u) ? -1.0 : 1.0;
    double speed = aspect * (0.55 + (double)(r2 % 100u) * 0.0025);
    st->shoot_active = 1;
    st->shoot_serial++;
    st->shoot_t0 = st->t;
    st->shoot_x = dir_x > 0.0
        ? aspect * (0.08 + (double)(r3 % 100u) * 0.0035)
        : aspect * (0.92 - (double)(r3 % 100u) * 0.0035);
    st->shoot_y = 0.04 + (double)(r4 % 100u) * 0.0022;
    st->shoot_vx = dir_x * speed;
    st->shoot_vy = 0.42 + (double)((r4 >> 8) % 100u) * 0.0020;
    st->shoot_life = 0.72 + (double)((r2 >> 8) % 100u) * 0.0040;
    uint32_t r5 = rng_next(st);
    st->next_shoot = st->t + st->shoot_life + 3.0 + (double)(r5 % 300u) * 0.01;
}

static void draw_stars(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const int cols = g->cols;
    const int rows = g->rows;
    const double t = st->t;
    static const double density[3] = { 0.024, 0.042, 0.060 };
    static const double speed[3] = { 0.18, 0.42, 0.90 };
    const SceneCache *sc = &g_scene_cache[2];
    const uint32_t *stars = sc->stars;
    const double *xcol = sc->xcol;
    const double *yrow = sc->yrow;
    int qx[3], qy[3];
    double trate[3];
    for (int layer = 0; layer < 3; layer++) {
        qx[layer] = (int)floor(0.5 - t * speed[layer]);
        qy[layer] = (int)floor(0.5 - t * speed[layer] * 0.30);
        trate[layer] = t * (0.7 + 0.45 * (double)layer);
    }

    for (int row = 0; row < rows; row++) {
        const uint32_t *rowp[3];
        for (int layer = 0; layer < 3; layer++) {
            unsigned ty = (unsigned)(row + qy[layer]) & (unsigned)(MIRA_STAR_TILE_H - 1);
            rowp[layer] = stars +
                ((size_t)layer * (size_t)MIRA_STAR_TILE_H + (size_t)ty) * (size_t)MIRA_STAR_TILE_W;
        }
        for (int col = 0; col < cols; col++) {
            for (int layer = 0; layer < 3; layer++) {
                unsigned tx = (unsigned)(col + qx[layer]) & (unsigned)(MIRA_STAR_TILE_W - 1);
                uint32_t lh = rowp[layer][tx];
                if ((double)(lh % 10000u) >= density[layer] * 10000.0) continue;
                double phase = (double)((lh >> 8) % 6283u) * 0.001;
                double tw = sin(trate[layer] + phase);

                char ch;
                unsigned char fg;
                if (layer == 0) {
                    if (tw > 0.45) { ch = '+'; fg = 8; }
                    else if (tw > -0.25) { ch = '.'; fg = 5; }
                    else { ch = '.'; fg = 2; }
                } else if (layer == 1) {
                    if (tw > 0.55) { ch = '*'; fg = 13; }
                    else if (tw > 0.05) { ch = '+'; fg = 9; }
                    else if (tw > -0.55) { ch = 'x'; fg = 6; }
                    else { ch = '.'; fg = 6; }
                } else {
                    if (tw > 0.50) { ch = '@'; fg = 15; }
                    else if (tw > 0.05) { ch = 'O'; fg = 13; }
                    else if (tw > -0.45) { ch = 'o'; fg = 9; }
                    else { ch = 'x'; fg = 6; }
                }
                put_cell(g, col, row, ch, fg);
                break;
            }
        }
    }

    /* Shooting star overlay. */
    if (st->shoot_active) {
        double age = t - st->shoot_t0;
        if (age >= 0.0 && age < st->shoot_life) {
            double hx = st->shoot_x + st->shoot_vx * age;
            double hy = st->shoot_y + st->shoot_vy * age;
            double vlen = sqrt(st->shoot_vx * st->shoot_vx + st->shoot_vy * st->shoot_vy);
            if (vlen > 1e-9) {
                double ux = st->shoot_vx / vlen;
                double uy = st->shoot_vy / vlen;
                double tail = 0.22 * aspect;
                double tol = 1.6 / (double)rows;
                char diag = (st->shoot_vx * st->shoot_vy > 0.0) ? '\\' : '/';
                char head = (st->shoot_serial & 1) ? '@' : '*';
                for (int row = 0; row < rows; row++) {
                    double py = yrow[row];
                    for (int col = 0; col < cols; col++) {
                        double px = xcol[col];
                        double dx = px - hx;
                        double dy = py - hy;
                        double along = dx * ux + dy * uy;
                        double perp = fabs(dx * uy - dy * ux);
                        if (perp > tol) continue;
                        if (along > tol || along < -tail) continue;
                        if (along >= -tol) {
                            put_cell(g, col, row, head, 15);
                            continue;
                        }
                        double tp = -along / tail;
                        if (tp < 0.14) {
                            put_cell(g, col, row, head, 15);
                        } else if (tp < 0.55) {
                            char ch = tp < 0.32 ? diag : '-';
                            put_cell(g, col, row, ch, tp < 0.32 ? 13 : 5);
                        } else {
                            char ch = tp < 0.78 ? '-' : '.';
                            put_cell(g, col, row, ch, tp < 0.78 ? 3 : 2);
                        }
                    }
                }
            }
        }
    }
}

static void draw_pulse(const MiraLiveState *st, MiraGrid *g, double aspect) {
    (void)aspect;
    const int cols = g->cols;
    const int rows = g->rows;
    const double t = st->t;
    static const char ramp[5] = { '.', ':', '+', '*', '#' };
    static const unsigned char ring_fg[3][2] = {
        { 5, 13 },  /* cyan */
        { 7, 14 },  /* magenta */
        { 4, 3 }    /* accent / text */
    };
    const SceneCache *sc = &g_scene_cache[3];
    const uint32_t *hash = sc->hash;
    const double *dist = sc->dist;
    const double trate0 = t * 0.34;
    const double trate1 = t * (0.34 - 0.13);
    const double inv_sp0 = 1.0 / 0.155;
    const double inv_sp1 = 1.0 / 0.235;
    const double inv_halfw = 1.0 / 0.145;
    const double inv_reach0 = 1.0 / 0.95;
    const double inv_reach1 = 1.0 / 1.20;

    for (int row = 0; row < rows; row++) {
        size_t base = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = base + (size_t)col;
            double r = dist[idx];
            if (r < 0.030) {
                put_cell(g, col, row, '@', 15);
                continue;
            }
            if (r < 0.058) {
                put_cell(g, col, row, r < 0.044 ? 'o' : '.', 13);
                continue;
            }
            uint32_t h = hash[idx];
            double dith = hash_unit(h);

            double best = 0.0;
            int best_band = 0;

            /* Band 0 (fine rings). */
            double q0 = r * inv_sp0 - trate0;
            double fq0 = fast_floor(q0);
            double d0 = fabs((q0 - fq0) - 0.5);
            if (d0 < 0.145) {
                double v = 1.0 - d0 * inv_halfw;
                double fade = 1.0 - r * inv_reach0;
                if (fade > 0.0) {
                    double inten = v * v * fade * fade * 1.15;
                    if (inten > best) {
                        best = inten;
                        best_band = (int)fq0;
                    }
                }
            }
            /* Band 1 (wide rings, offset by half a period). */
            double q1 = r * inv_sp1 - trate1 + 0.5;
            double fq1 = fast_floor(q1);
            double d1 = fabs((q1 - fq1) - 0.5);
            if (d1 < 0.145) {
                double v = 1.0 - d1 * inv_halfw;
                double fade = 1.0 - r * inv_reach1;
                if (fade > 0.0) {
                    double inten = v * v * fade * fade * 1.15;
                    if (inten > best) {
                        best = inten;
                        best_band = (int)fq1;
                    }
                }
            }

            if (best > 0.045) {
                double qv = best * 4.2 + dith * 0.9;
                int tier = (int)qv;
                if (tier > 4) tier = 4;
                if (tier >= 1) {
                    int b = ((best_band % 3) + 3) % 3;
                    unsigned char fg = tier >= 3 ? ring_fg[b][1] : ring_fg[b][0];
                    put_cell(g, col, row, ramp[tier], fg);
                }
            }
        }
    }
}


static void base_set(MiraCell *base, int cols, int rows, int col, int row,
                     char ch, unsigned char fg) {
    if (!base || col < 0 || col >= cols || row < 0 || row >= rows) return;
    MiraCell *c = &base[(size_t)row * (size_t)cols + (size_t)col];
    c->ch = ch;
    c->fg = fg;
}

/* ================================================================== */
/* Torii Dusk (kyoto)                                                  */
/* ================================================================== */

#define KYOTO_WATER_Y 0.675

static void build_kyoto_base(SceneCache *sc, int cols, int rows,
                             double aspect, uint32_t seed) {
    MiraCell *base = sc->base;
    const double mx = aspect * 0.27;
    const double my = 0.175;
    const double mr = 0.095;
    const double xg = aspect * 0.58;
    const double halfw = aspect * 0.21;
    const double pw = aspect * 0.0105;

    for (int col = 0; col < cols; col++) {
        double x = sc->xcol[col];
        double yf = 0.585 + 0.045 * sin(x * 2.2 + 0.4)
                  + 0.022 * sin(x * 5.7 + 1.1) + 0.008 * sin(x * 13.0);
        double yn = 0.635 + 0.030 * sin(x * 1.35 + 2.1)
                  + 0.016 * sin(x * 4.4 + 0.3);
        for (int row = 0; row < rows; row++) {
            double y = sc->yrow[row];
            size_t idx = (size_t)row * (size_t)cols + (size_t)col;
            uint32_t h = sc->hash[idx];
            MiraCell *out = &base[idx];
            double hu = hash_unit(h);

            /* Moon disc and faint halo. */
            double mdx = x - mx, mdy = y - my;
            double md2 = mdx * mdx + mdy * mdy;
            if (md2 < mr * mr) {
                double q = sqrt(md2) / mr;
                if (q < 0.34) {
                    out->ch = '@'; out->fg = 15;
                } else if (q < 0.62) {
                    if (hu < 0.20) { out->ch = 'o'; out->fg = 2; }
                    else { out->ch = 'O'; out->fg = 15; }
                } else if (q < 0.84) {
                    if (hu < 0.28) { out->ch = ':'; out->fg = 2; }
                    else { out->ch = 'o'; out->fg = 13; }
                } else if (q < 0.97) {
                    out->ch = '.'; out->fg = hu < 0.5 ? 13 : 3;
                }
                continue;
            } else if (md2 < mr * mr * 1.65 && hu < 0.16) {
                out->ch = '.'; out->fg = 2;
                continue;
            }

            if (y >= KYOTO_WATER_Y) {
                uint32_t hw = hash_u32((uint32_t)col, (uint32_t)row, seed ^ 0x77u);
                uint32_t m = hw % 100u;
                if (m < 14u) {
                    out->ch = ((hw >> 8) & 1u) ? '~' : '-';
                    out->fg = 2;
                } else if (m < 24u) {
                    out->ch = '.'; out->fg = 1;
                }
            } else if (y >= yn) {
                double crest = y - yn;
                if (crest < 0.013) { out->ch = '^'; out->fg = 3; }
                else { out->ch = '#'; out->fg = 2; }
            } else if (y >= yf) {
                double crest = y - yf;
                if (crest < 0.012) { out->ch = '^'; out->fg = 2; }
                else { out->ch = '#'; out->fg = 1; }
            }

            /* Vermilion torii gate in front of the ridge line. */
            if (y > 0.235 && y < KYOTO_WATER_Y) {
                double adx = fabs(x - xg);
                int drew = 0;
                if (adx <= halfw) {
                    double r = adx / halfw;
                    double bend = 0.022 * r * r * r;
                    double ytop = 0.292 - bend;
                    double ybot = 0.292 + 0.048 - bend;
                    if (y >= ytop && y <= ybot) {
                        if (y - ytop < 0.011) { out->ch = '='; out->fg = 10; }
                        else { out->ch = '#'; out->fg = 11; }
                        drew = 1;
                    }
                }
                if (!drew && adx <= halfw * 0.80 && y >= 0.368 && y <= 0.399) {
                    out->ch = '='; out->fg = 11;
                    if (y < 0.379) out->fg = 10;
                    drew = 1;
                }
                if (!drew && adx <= aspect * 0.016 && y >= 0.318 && y <= 0.370) {
                    out->ch = '|'; out->fg = 11;
                    drew = 1;
                }
                double t = (y - 0.338) / (KYOTO_WATER_Y - 0.338);
                if (t < 0.0) t = 0.0;
                if (t > 1.0) t = 1.0;
                double pxc = halfw * 0.60 * (0.94 + 0.06 * t);
                double pww = pw * (0.85 + 0.15 * t);
                double pdx = fabs(adx - pxc);
                if (!drew && y >= 0.338 && y <= KYOTO_WATER_Y && pdx <= pww) {
                    if (pdx > pww * 0.55) { out->ch = '|'; out->fg = 10; }
                    else { out->ch = '#'; out->fg = 11; }
                    drew = 1;
                }
                if (!drew && y > KYOTO_WATER_Y - 0.018 &&
                    fabs(adx - halfw * 0.60) <= pww * 1.7) {
                    out->ch = '='; out->fg = 11;
                }
            }
        }
    }
}

static void draw_kyoto(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const SceneCache *sc = &g_scene_cache[4];
    if (!sc->base) return;
    const int cols = g->cols, rows = g->rows;
    const double t = st->t;
    const double mx = aspect * 0.27;
    const double xg = aspect * 0.58;
    const double halfw = aspect * 0.21;
    size_t n = (size_t)cols * (size_t)rows;
    memcpy(g->cur, sc->base, n * sizeof(MiraCell));

    /* Sky stars, only where the base is empty. */
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        if (y >= 0.56) break;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = basei + (size_t)col;
            if (sc->base[idx].ch != 0) continue;
            uint32_t h = sc->hash[idx];
            if ((h % 1000u) >= 4u) continue;
            double phase = (double)((h >> 10) % 628u) * 0.01;
            double tw = sin(t * 0.9 + phase);
            if (tw > -0.2) {
                put_cell(g, col, row, tw > 0.6 ? '+' : '.', tw > 0.6 ? 3 : 2);
            }
        }
    }

    /* Slow drifting cloud bands (drawn over the moon). */
    for (int k = 0; k < 3; k++) {
        double kd = (double)k;
        double yc = 0.10 + 0.075 * kd + 0.016 * sin(t * 0.08 + kd * 1.7);
        double th = 0.020 + 0.009 * kd;
        double drift = t * (0.012 + 0.006 * kd) / aspect;
        for (int row = 0; row < rows; row++) {
            double y = sc->yrow[row];
            if (y >= KYOTO_WATER_Y) break;
            double dy = y - yc;
            if (dy < 0.0) dy = -dy;
            if (dy >= th) continue;
            double env = 1.0 - dy / th;
            for (int col = 0; col < cols; col++) {
                double u = sc->xcol[col] / aspect + drift;
                double w = 0.62 * sin(MIRA_TAU * (u * 1.4 + kd * 0.31) + kd * 2.1)
                         + 0.38 * sin(MIRA_TAU * (u * 3.6 - kd * 0.17) + kd * 1.3);
                if (w * env <= 0.16) continue;
                uint32_t h = hash_u32((uint32_t)col, (uint32_t)row,
                                      st->seed ^ (0x900u + (uint32_t)k));
                if ((h & 3u) >= 2u) continue;
                char ch = ((h >> 3) & 1u) ? ':' : (((h >> 4) & 1u) ? '.' : '~');
                put_cell(g, col, row, ch, (h & 7u) == 0u ? 3 : 2);
            }
        }
    }

    /* Gentle water shimmer. */
    int shift = (int)(t * 4.0);
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        if (y < KYOTO_WATER_Y) continue;
        for (int col = 0; col < cols; col++) {
            unsigned ph = (unsigned)(col + row * 7 + shift);
            if ((ph % 11u) == 0u) {
                put_cell(g, col, row, ((ph >> 2) & 1u) ? '~' : '-',
                         ((ph >> 3) & 7u) == 0u ? 3 : 2);
            }
        }
    }

    /* Moon reflection column. */
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        if (y < KYOTO_WATER_Y) continue;
        double depth = (y - KYOTO_WATER_Y) / (1.0 - KYOTO_WATER_Y);
        double width = 0.030 + 0.075 * depth;
        double cxr = mx + 0.034 * sin(t * 1.1 + (double)row * 0.9) * (0.25 + depth);
        int c0 = (int)((cxr - width) / aspect * (double)cols);
        int c1 = (int)((cxr + width) / aspect * (double)cols);
        if (c0 < 0) c0 = 0;
        if (c1 >= cols) c1 = cols - 1;
        for (int col = c0; col <= c1; col++) {
            double x = sc->xcol[col];
            double off = fabs(x - cxr) / width;
            double ph = sin(t * 2.3 + (double)row * 1.35 + (double)col * 0.55);
            if (ph + (1.0 - off) * 0.7 <= 0.25) continue;
            char ch = ph > 0.55 ? '=' : (ph > 0.1 ? '~' : '-');
            unsigned char fg = (1.0 - off) < 0.25 ? 13 : 15;
            if (ph > 0.78) fg = 15;
            put_cell(g, col, row, ch, fg);
        }
    }

    /* Torii reflections under both pillars. */
    for (int side = -1; side <= 1; side += 2) {
        double bx = xg + (double)side * halfw * 0.60;
        for (int row = 0; row < rows; row++) {
            double y = sc->yrow[row];
            if (y < KYOTO_WATER_Y) continue;
            double depth = (y - KYOTO_WATER_Y) / (1.0 - KYOTO_WATER_Y);
            double width = 0.018 + 0.036 * depth;
            double cxr = bx + 0.030 * sin(t * 1.4 + (double)row * 1.1) * (0.3 + depth);
            int c0 = (int)((cxr - width) / aspect * (double)cols);
            int c1 = (int)((cxr + width) / aspect * (double)cols);
            if (c0 < 0) c0 = 0;
            if (c1 >= cols) c1 = cols - 1;
            for (int col = c0; col <= c1; col++) {
                if (((col * 3 + row + (int)(t * 8.0)) & 3) != 0) continue;
                put_cell(g, col, row, ((row + (int)(t * 5.0)) & 1) ? '~' : '|',
                         depth < 0.45 ? 11 : (depth < 0.75 ? 10 : 2));
            }
        }
    }

    /* Falling petals. */
    for (int i = 0; i < 44; i++) {
        uint32_t h1 = hash_u32((uint32_t)i, 11u, st->seed);
        uint32_t h2 = hash_u32((uint32_t)i, 29u, st->seed);
        double u1 = hash_unit(h1), u2 = hash_unit(h2);
        double vx = 0.045 + u1 * 0.055;
        double vy = 0.055 + u2 * 0.060;
        double px = hash_unit(hash_u32((uint32_t)i, 3u, st->seed)) * aspect + t * vx;
        px -= aspect * fast_floor(px / aspect);
        if (px < 0.0) px += aspect;
        double py = hash_unit(hash_u32((uint32_t)i, 5u, st->seed)) + t * vy;
        py -= fast_floor(py);
        if (py < 0.0) py += 1.0;
        px += 0.014 * sin(t * 1.8 + (double)i * 1.7);
        int col = (int)(px / aspect * (double)cols);
        int row = (int)(py * (double)rows);
        if (col < 0 || col >= cols || row < 0 || row >= rows) continue;
        static const char pg[4] = { '*', '.', ',', ';' };
        char ch = pg[i & 3];
        unsigned char fg = (i % 3 == 0) ? 12 : 7;
        put_cell(g, col, row, ch, fg);
    }
}

/* ================================================================== */
/* Neon Rain (neon)                                                    */
/* ================================================================== */

#define NEON_WATER_Y 0.745

static void build_neon_base(SceneCache *sc, int cols, int rows,
                            double aspect, uint32_t seed) {
    MiraCell *base = sc->base;
    (void)aspect;
    static const double layer_top[3] = { 0.520, 0.445, 0.335 };
    static const double layer_var[3] = { 0.095, 0.115, 0.135 };
    static const unsigned char body_fg[3] = { 1, 1, 2 };
    static const char body_ch[3] = { '#', '#', '#' };
    const double slice = 0.082;

    /* Faint static sky glow near the horizon (sparse dots). */
    for (int col = 0; col < cols; col++) {
        double x = sc->xcol[col];
        for (int row = 0; row < rows; row++) {
            double y = sc->yrow[row];
            if (y >= NEON_WATER_Y) continue;
            size_t idx = (size_t)row * (size_t)cols + (size_t)col;
            uint32_t h = sc->hash[idx];
            if (y > 0.50 && (h % 1000u) < 8u) {
                base[idx].ch = '.';
                base[idx].fg = 1;
            } else if (y < 0.50 && (h % 1000u) < 3u) {
                base[idx].ch = '.';
                base[idx].fg = (h & 4u) ? 3 : 2;
            }
            (void)x;
        }
    }

    for (int layer = 0; layer < 3; layer++) {
        for (int col = 0; col < cols; col++) {
            double x = sc->xcol[col];
            double bx = (x + (double)layer * 0.031) / slice;
            int bi = (int)fast_floor(bx);
            double frac = bx - (double)bi;
            uint32_t bh = hash_u32((uint32_t)(bi + 1000 * layer), (uint32_t)(layer + 17), seed);
            double top_y = layer_top[layer] + layer_var[layer] * hash_unit(bh);
            if (layer == 2 && (bh % 7u) == 0u) top_y -= 0.055;
            int near_left = frac < 0.08;
            int near_right = frac > 0.92;
            for (int row = 0; row < rows; row++) {
                double y = sc->yrow[row];
                if (y < top_y || y >= NEON_WATER_Y) continue;
                size_t idx = (size_t)row * (size_t)cols + (size_t)col;
                MiraCell *out = &base[idx];
                double ly = (y - top_y);
                if (ly < 0.016 && !near_left && !near_right) {
                    /* Roof edge/parapet. */
                    out->ch = '=';
                    out->fg = (unsigned char)(body_fg[layer] + (layer == 2 ? 1 : 0));
                    continue;
                }
                /* Rooftop antenna on some buildings. */
                if (layer == 2 && (bh % 5u) == 0u && frac > 0.45 && frac < 0.55 &&
                    y >= top_y - 0.065 && y < top_y) {
                    out->ch = '|';
                    out->fg = 3;
                    continue;
                }
                if (near_left || near_right) {
                    out->ch = '|';
                    out->fg = body_fg[layer];
                    continue;
                }
                out->ch = body_ch[layer];
                out->fg = body_fg[layer];

                /* Lit windows: a regular grid with seeded occupancy and colour. */
                if (ly > 0.022 && y < NEON_WATER_Y - 0.012 &&
                    (col & 1) == 0 && (row & 1) == 0) {
                    uint32_t wh = hash_u32((uint32_t)col, (uint32_t)row,
                                           seed ^ (0x51u + (uint32_t)layer * 97u));
                    uint32_t occ = wh % 100u;
                    uint32_t limit = layer == 0 ? 34u : (layer == 1 ? 44u : 52u);
                    if (occ < limit) {
                        uint32_t c = (wh >> 8) % 100u;
                        unsigned char fg;
                        if (c < 32u) fg = 8;       /* warm yellow */
                        else if (c < 52u) fg = 10; /* orange */
                        else if (c < 68u) fg = 6;  /* blue */
                        else if (c < 80u) fg = 5;  /* cyan */
                        else if (c < 88u) fg = 7;  /* magenta */
                        else fg = 15;              /* white */
                        if (layer == 0 && (wh & 32u)) fg = 2;
                        char ch = (occ < limit / 2u) ? '+' : ((occ < limit - 4u) ? ':' : '*');
                        out->ch = ch;
                        out->fg = fg;
                    }
                }
            }
        }
    }

    /* Neon sign bars on two near buildings. */
    for (int s = 0; s < 2; s++) {
        int bi = s == 0 ? 3 : 9;
        double x0 = ((double)bi - 0.25) * slice - 0.062;
        double x1 = x0 + 0.030;
        double y0 = s == 0 ? 0.40 : 0.48;
        double y1 = s == 0 ? 0.62 : 0.64;
        unsigned char fg = s == 0 ? 7 : 4;
        for (int row = 0; row < rows; row++) {
            double y = sc->yrow[row];
            if (y < y0 || y > y1) continue;
            for (int col = 0; col < cols; col++) {
                double x = sc->xcol[col];
                if (x < x0 || x > x1) continue;
                if (((row + s) & 1) == 0) {
                    base_set(base, cols, rows, col, row, '=', fg);
                }
            }
        }
    }

    /* Water base. */
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        if (y < NEON_WATER_Y) continue;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            uint32_t hw = hash_u32((uint32_t)col, (uint32_t)row, seed ^ 0xA5u);
            uint32_t m = hw % 100u;
            MiraCell *out = &base[basei + (size_t)col];
            out->ch = 0; out->fg = 0;
            if (m < 12u) {
                out->ch = ((hw >> 8) & 1u) ? '~' : '-';
                out->fg = 2;
            } else if (m < 20u) {
                out->ch = '.'; out->fg = 1;
            }
        }
    }
}

static void draw_neon(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const SceneCache *sc = &g_scene_cache[5];
    if (!sc->base) return;
    const int cols = g->cols, rows = g->rows;
    const double t = st->t;
    size_t n = (size_t)cols * (size_t)rows;
    memcpy(g->cur, sc->base, n * sizeof(MiraCell));

    /* Animated wet-water reflections. */
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        if (y < NEON_WATER_Y) continue;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            uint32_t tw = hash_u32((uint32_t)col, (uint32_t)row,
                                   st->seed ^ (uint32_t)(t * 3.0) ^ 0x3C3Cu);
            if ((tw % 100u) >= 9u) continue;
            uint32_t c = (tw >> 8) % 100u;
            unsigned char fg;
            if (c < 28u) fg = 6;
            else if (c < 48u) fg = 7;
            else if (c < 68u) fg = 8;
            else if (c < 82u) fg = 4;
            else if (c < 92u) fg = 5;
            else fg = 15;
            char ch = ((tw >> 16) & 1u) ? '~' : '-';
            (void)basei;
            put_cell(g, col, row, ch, fg);
        }
    }

    /* Blinking rooftop beacons. */
    double blink = sin(t * 2.4);
    if (blink > 0.15) {
        for (int s = 0; s < 2; s++) {
            int col = s == 0 ? (cols * 3) / 4 : (cols * 2) / 5;
            if (col < 0 || col >= cols) continue;
            for (int row = 0; row < rows; row++) {
                double y = sc->yrow[row];
                if (y >= NEON_WATER_Y) break;
                const MiraCell *c = &sc->base[(size_t)row * (size_t)cols + (size_t)col];
                if (c->ch != 0 && c->fg > 0 && c->fg <= 2) {
                    put_cell(g, col, row, '*', 11);
                    break;
                }
            }
        }
    }

    /* Slanted rain streaks in two depths. */
    int ndrops = (cols * rows) / 210;
    if (ndrops < 24) ndrops = 24;
    if (ndrops > 260) ndrops = 260;
    for (int i = 0; i < ndrops; i++) {
        uint32_t h1 = hash_u32((uint32_t)i, 71u, st->seed);
        uint32_t h2 = hash_u32((uint32_t)i, 113u, st->seed);
        uint32_t h3 = hash_u32((uint32_t)i, 157u, st->seed);
        int layer = (int)(h3 & 1u);
        double speed = layer ? 1.05 + hash_unit(h1) * 0.5
                             : 0.72 + hash_unit(h1) * 0.35;
        double u = hash_unit(h1);
        double px = (u * aspect + t * (-0.055 * (layer ? 1.5 : 1.0)));
        px -= aspect * fast_floor(px / aspect);
        if (px < 0.0) px += aspect;
        double py = hash_unit(h2) + t * speed;
        py -= fast_floor(py);
        if (py < 0.0) py += 1.0;
        int col = (int)(px / aspect * (double)cols);
        int row = (int)(py * (double)rows);
        if (col < 0 || col >= cols || row < 0 || row >= rows) continue;
        char ch = layer ? '/' : '.';
        unsigned char fg = layer ? 5 : 6;
        if (layer == 0 && (h3 & 2u)) fg = 2;
        put_cell(g, col, row, ch, fg);
        if (layer && row > 0 && (h3 & 4u)) {
            put_cell(g, col, row - 1, '.', 2);
        }
    }
}

/* ================================================================== */
/* Ringed Giant (orbit)                                                */
/* ================================================================== */

#define ORBIT_TILT (-0.32)

static void build_orbit_base(SceneCache *sc, int cols, int rows,
                             double aspect, uint32_t seed) {
    MiraCell *base = sc->base;
    float *rn_arr = sc->cellf1;
    if (!base || !rn_arr) return;
    const double cx = aspect * 0.50, cy = 0.50;
    const double R = 0.255;
    const double ring_a = 0.455, ring_b = 0.112;
    const double ct = cos(ORBIT_TILT), stl = sin(ORBIT_TILT);
    const double lx = -0.54, ly = -0.42, lz = 0.73;
    static const char ramp[9] = { '.', ':', '-', '=', '+', '*', '#', '%', '@' };

    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        double dy = y - cy;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = basei + (size_t)col;
            double x = sc->xcol[col];
            double dx = x - cx;
            uint32_t h = sc->hash[idx];
            double hu = hash_unit(h);

            double u = dx * ct + dy * stl;
            double v = -dx * stl + dy * ct;
            double rn = 2.0;
            if (u <= ring_a * 1.03 && u >= -ring_a * 1.03 &&
                v <= ring_b * 1.03 && v >= -ring_b * 1.03) {
                rn = sqrt((u * u) / (ring_a * ring_a) + (v * v) / (ring_b * ring_b));
            }
            rn_arr[idx] = (float)rn;

            double rr = dx * dx + dy * dy;
            if (rr < R * R) {
                double nz = sqrt(R * R - rr) / R;
                double nx = dx / R, ny = dy / R;
                double diff = nx * lx + ny * ly + nz * lz;
                if (diff < 0.0) diff = 0.0;
                double lat = ny + 0.10 * nx * nx;
                double band = 0.5 + 0.5 * sin(lat * 21.0 + 0.7 * sin(lat * 8.0));
                double fine = 0.5 + 0.5 * sin(lat * 67.0 + 1.3);
                double bright = (0.14 + 0.86 * diff) * (0.66 + 0.34 * band)
                              + 0.06 * (fine - 0.5);
                if (bright < 0.03) {
                    if (rr > R * R * 0.81) { base[idx].ch = '.'; base[idx].fg = 1; }
                    continue;
                }
                double qv = bright * 7.4 + hu * 1.0;
                int tier = (int)qv;
                if (tier < 1) tier = 1;
                if (tier > 8) tier = 8;
                unsigned char fg;
                if (tier <= 2) fg = 2;
                else if (tier <= 4) fg = 3;
                else if (tier <= 5) fg = 8;
                else if (tier == 6) fg = 10;
                else if (tier == 7) fg = 13;
                else fg = 15;
                base[idx].ch = ramp[tier];
                base[idx].fg = fg;
                continue;
            }

            /* Sparse static star field, varied by the scene seed. */
            uint32_t hs = h ^ (seed * 2654435761u);
            if ((hs % 1000u) < 3u) {
                base[idx].ch = '.';
                base[idx].fg = (hs & 4u) ? 3 : 2;
            }
        }
    }
}

static void draw_orbit(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const SceneCache *sc = &g_scene_cache[6];
    if (!sc->base || !sc->cellf1) return;
    const int cols = g->cols, rows = g->rows;
    const double t = st->t;
    size_t n = (size_t)cols * (size_t)rows;
    memcpy(g->cur, sc->base, n * sizeof(MiraCell));

    const double cx = aspect * 0.50, cy = 0.50;
    const double R = 0.255;
    const double ct = cos(ORBIT_TILT), stl = sin(ORBIT_TILT);

    /* Animated ring shimmer and twinkling stars. */
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        double dy = y - cy;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            size_t idx = basei + (size_t)col;
            double rn = (double)sc->cellf1[idx];
            if (rn > 0.66 && rn < 1.02) {
                double x = sc->xcol[col];
                double dx = x - cx;
                double v = -dx * stl + dy * ct;
                double rr = dx * dx + dy * dy;
                if (!(v <= 0.0 && rr < R * R)) {
                    double dens = 0.0;
                    if (rn < 0.80) dens = 0.85;
                    else if (rn < 0.85) dens = 0.18; /* Cassini gap */
                    else if (rn < 0.97) dens = 0.72;
                    else if (rn < 1.00) dens = 0.30;
                    if (dens > 0.0) {
                        double hu = hash_unit(sc->hash[idx]);
                        double grain = 0.5 + 0.5 * sin(rn * 160.0 + hu * 3.0);
                        double shimmer = 0.5 + 0.5 * sin(t * 0.7 + rn * 30.0 + dx * 2.0);
                        double alpha = dens * (0.55 + 0.30 * grain + 0.15 * shimmer);
                        if (alpha >= 0.18 && hu <= alpha * 1.55) {
                            char ch;
                            unsigned char fg;
                            if (alpha > 0.72) { ch = '='; fg = 12; }
                            else if (alpha > 0.52) { ch = '~'; fg = 3; }
                            else if (alpha > 0.34) { ch = '-'; fg = 2; }
                            else { ch = '.'; fg = 2; }
                            if (v > 0.0 && shimmer > 0.75 && alpha > 0.45) fg = 15;
                            put_cell(g, col, row, ch, fg);
                            continue;
                        }
                    }
                }
            }
            if (sc->base[idx].ch == '.' && sc->base[idx].fg >= 2) {
                uint32_t h = sc->hash[idx];
                double phase = (double)((h >> 8) % 628u) * 0.01;
                double tw = sin(t * 0.8 + phase);
                if (tw > 0.35) put_cell(g, col, row, '+', (h & 4u) ? 3 : 2);
                if ((h % 6000u) == 0u && tw > 0.1) put_cell(g, col, row, '*', 13);
            }
        }
    }

    /* Slow-moving storm oval on the planet: soft, textured swirl that lets the
     * planet bands show through instead of pasting a solid blob over them. */
    double snx = 0.10 + 0.07 * sin(t * 0.11);
    double sny = 0.15;
    double srx = 0.25, sry = 0.10;
    double scx = cx + R * snx;
    double scy = cy + R * sny;
    int r0 = (int)((scy - R * sry) * (double)rows) - 1;
    int r1 = (int)((scy + R * sry) * (double)rows) + 1;
    int c0 = (int)((scx - R * srx) / aspect * (double)cols) - 1;
    int c1 = (int)((scx + R * srx) / aspect * (double)cols) + 1;
    if (r0 < 0) r0 = 0;
    if (c0 < 0) c0 = 0;
    if (r1 >= rows) r1 = rows - 1;
    if (c1 >= cols) c1 = cols - 1;
    for (int row = r0; row <= r1; row++) {
        double y = sc->yrow[row];
        double dy = y - cy;
        size_t basei = (size_t)row * (size_t)cols;
        for (int col = c0; col <= c1; col++) {
            double x = sc->xcol[col];
            double dx = x - cx;
            if (dx * dx + dy * dy >= R * R) continue;
            double nx = dx / R, ny = dy / R;
            double ex = (nx - snx) / srx, ey = (ny - sny) / sry;
            double storm = ex * ex + ey * ey;
            if (storm >= 1.0) continue;
            size_t idx = basei + (size_t)col;
            if ((sc->hash[idx] & 3u) == 0u) continue;
            double q = 1.0 - storm;
            double arm = 0.82 + 0.18 * sin(ex * 2.6 + ey * 2.2 + t * 0.3);
            double v = q * arm;
            if (v > 0.72) put_cell(g, col, row, '%', 11);
            else if (v > 0.45) put_cell(g, col, row, '#', 10);
            else if (v > 0.22) put_cell(g, col, row, '*', 10);
            else put_cell(g, col, row, '~', 8);
        }
    }

    /* One small moon on a slow orbit. */
    double ma = t * 0.22 + 1.1;
    double mox = cx + cos(ma) * aspect * 0.36;
    double moy = cy + sin(ma) * 0.20;
    double mr = 0.030;
    for (int row = 0; row < rows; row++) {
        double y = sc->yrow[row];
        double dy = y - moy;
        if (dy < -mr || dy > mr) continue;
        for (int col = 0; col < cols; col++) {
            double x = sc->xcol[col];
            double dx = x - mox;
            double d2 = dx * dx + dy * dy;
            if (d2 >= mr * mr) continue;
            double q = sqrt(d2) / mr;
            if (q < 0.55) put_cell(g, col, row, '@', 15);
            else if (q < 0.82) put_cell(g, col, row, 'O', 13);
            else put_cell(g, col, row, '.', 2);
        }
    }
}

static void build_scene_base(int scene, SceneCache *sc, int cols, int rows,
                             double aspect, uint32_t seed) {
    if (!sc || !sc->base) return;
    switch (scene) {
    case 4: build_kyoto_base(sc, cols, rows, aspect, seed); break;
    case 5: build_neon_base(sc, cols, rows, aspect, seed); break;
    case 6: build_orbit_base(sc, cols, rows, aspect, seed); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* Lifecycle                                                           */
/* ------------------------------------------------------------------ */

static int normalize_scene(int scene) {
    if (scene < 0 || scene >= MIRA_SCENE_COUNT) return 0;
    return scene;
}

void mira_live_init(MiraLiveState *st, int scene, uint32_t seed) {
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->scene = normalize_scene(scene);
    st->seed = seed;
    st->rng = seed ? seed : 0x9e3779b9u;
    st->t = 0.0;
    st->shoot_active = 0;
    st->shoot_serial = 0;
    st->shoot_t0 = 0.0;
    st->shoot_x = st->shoot_y = 0.0;
    st->shoot_vx = st->shoot_vy = 0.0;
    st->shoot_life = 0.0;
    uint32_t r = rng_next(st);
    st->next_shoot = 0.35 + (double)(r % 400u) * 0.001;
}

void mira_live_step(MiraLiveState *st, double dt) {
    if (!st) return;
    if (!(dt > 0.0)) dt = 0.0;
    if (dt > 0.25) dt = 0.25;
    st->t += dt;

    if (st->shoot_active && st->t >= st->shoot_t0 + st->shoot_life) {
        st->shoot_active = 0;
        if (st->next_shoot < st->t + 0.1) st->next_shoot = st->t + 0.1;
    }
    if (!st->shoot_active && st->t >= st->next_shoot) {
        /* Reference 16:9 aspect keeps spawn state independent of grid size;
         * the scene draws the streak using the live aspect. */
        shoot_spawn(st, MIRA_ASPECT_REF);
    }
}

void mira_live_draw(const MiraLiveState *st, MiraGrid *grid) {
    if (!st || !grid || !grid->cur) return;
    if (grid->cols < 1 || grid->rows < 1) return;
    size_t n = (size_t)grid->cols * (size_t)grid->rows;
    memset(grid->cur, 0, n * sizeof(MiraCell));
    double aspect = ((double)grid->cols * (double)MIRA_CELL_W)
                  / ((double)grid->rows * (double)MIRA_CELL_H);
    if (!(aspect > 0.0)) return;
    int scene = normalize_scene(st->scene);
    if (scene_cache_get(scene, st->seed, grid->cols, grid->rows, aspect) == NULL) return;
    switch (scene) {
    case 0: draw_tide(st, grid, aspect); break;
    case 1: draw_aurora(st, grid, aspect); break;
    case 2: draw_stars(st, grid, aspect); break;
    case 3: draw_pulse(st, grid, aspect); break;
    case 4: draw_kyoto(st, grid, aspect); break;
    case 5: draw_neon(st, grid, aspect); break;
    case 6: draw_orbit(st, grid, aspect); break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* Grid                                                                */
/* ------------------------------------------------------------------ */

int mira_grid_init(MiraGrid *g, int cols, int rows) {
    if (!g) return -1;
    memset(g, 0, sizeof(*g));
    if (cols < 1 || rows < 1 || cols > 2000 || rows > 2000) return -1;
    size_t n = (size_t)cols * (size_t)rows;
    if (n > (size_t)-1 / sizeof(MiraCell)) return -1;
    g->cur = (MiraCell *)calloc(n, sizeof(MiraCell));
    g->prev = (MiraCell *)calloc(n, sizeof(MiraCell));
    if (!g->cur || !g->prev) {
        free(g->cur);
        free(g->prev);
        memset(g, 0, sizeof(*g));
        return -1;
    }
    g->cols = cols;
    g->rows = rows;
    return 0;
}

void mira_grid_free(MiraGrid *g) {
    if (!g) return;
    free(g->cur);
    free(g->prev);
    memset(g, 0, sizeof(*g));
}

void mira_grid_clear(MiraGrid *g) {
    if (!g || !g->cur || !g->prev) return;
    if (g->cols < 1 || g->rows < 1) return;
    size_t n = (size_t)g->cols * (size_t)g->rows;
    memset(g->cur, 0, n * sizeof(MiraCell));
    memset(g->prev, 0, n * sizeof(MiraCell));
}

void mira_grid_sync(MiraGrid *g) {
    if (!g || !g->cur || !g->prev) return;
    if (g->cols < 1 || g->rows < 1) return;
    size_t n = (size_t)g->cols * (size_t)g->rows;
    memcpy(g->prev, g->cur, n * sizeof(MiraCell));
}
