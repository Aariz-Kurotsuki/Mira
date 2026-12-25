#include "live/live.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MIRA_ASPECT_REF (16.0 / 9.0)
#define MIRA_TAU 6.28318530717958647692

static const MiraSceneInfo mira_scenes[] = {
    { "tide",   "Moonlit Tide",    "A calm ASCII sea under a moon" },
    { "aurora", "Aurora Curtains", "Drifting ribbons of glyph light" },
    { "stars",  "Star Drift",      "Parallax stars and shooting stars" },
    { "pulse",  "Ripple Pulse",    "Slow rings echoing from the center" }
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

    uint32_t muted = p ? parse_or(p->muted, 0x6b7a99u) : 0x6b7a99u;
    uint32_t fg = p ? parse_or(p->foreground, 0xe6edf7u) : 0xe6edf7u;
    uint32_t accent = p ? parse_or(p->accent, 0x6ea8ffu) : 0x6ea8ffu;
    uint32_t cyan = p ? parse_or(p->cyan, 0x5ee1e6u) : 0x5ee1e6u;
    uint32_t blue = p ? parse_or(p->blue, 0x5b8cffu) : 0x5b8cffu;
    uint32_t magenta = p ? parse_or(p->magenta, 0xd87bffu) : 0xd87bffu;
    uint32_t yellow = p ? parse_or(p->yellow, 0xf2d16bu) : 0xf2d16bu;
    uint32_t green = p ? parse_or(p->green, 0x7ee787u) : 0x7ee787u;
    uint32_t orange = p ? parse_or(p->orange, 0xffab70u) : 0xffab70u;
    uint32_t red = p ? parse_or(p->red, 0xff6b81u) : 0xff6b81u;

    out->colors[0] = bg;
    out->colors[1] = mix_rgb(bg, muted, 0.55);
    out->colors[2] = muted;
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
    uint32_t bg_l = bg ? rgb_luma(bg & 0xffffffu) : 7u;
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

static void put_cell(MiraGrid *g, int col, int row, char ch, unsigned char fg) {
    MiraCell *c = &g->cur[row * g->cols + col];
    c->ch = ch;
    c->fg = fg;
}

/* ------------------------------------------------------------------ */
/* Scenes                                                              */
/* ------------------------------------------------------------------ */

static void draw_tide(const MiraLiveState *st, MiraGrid *g, double aspect) {
    const int cols = g->cols;
    const int rows = g->rows;
    const double t = st->t;
    const double horizon = 0.42;
    const double moon_x = aspect * 0.78;
    const double moon_y = 0.19;
    const double moon_r = 0.11;
    static const char sky_star_set[] = ".+'`";

    for (int row = 0; row < rows; row++) {
        double y = ((double)row + 0.5) / (double)rows;
        for (int col = 0; col < cols; col++) {
            double x = ((double)col + 0.5) / (double)cols * aspect;
            uint32_t h = hash_u32((uint32_t)col, (uint32_t)row, st->seed);
            double dith = hash_unit(h);

            if (y < horizon) {
                double dx = x - moon_x;
                double dy = y - moon_y;
                double dist = sqrt(dx * dx + dy * dy);
                if (dist <= moon_r) {
                    if (dist < moon_r * 0.45) put_cell(g, col, row, '@', 15);
                    else if (dist < moon_r * 0.80) put_cell(g, col, row, '@', 13);
                    else put_cell(g, col, row, '%', 13);
                    continue;
                }
                if (dist <= moon_r * 1.9) {
                    double edge = 1.0 - (dist - moon_r) / (moon_r * 0.9);
                    double phase = (double)((h >> 16) % 628u) * 0.01;
                    double tw = 0.5 + 0.5 * sin(t * 1.1 + phase);
                    if (dith < 0.38 * edge * (0.4 + 0.6 * tw)) {
                        put_cell(g, col, row, dith < 0.12 ? '+' : '.', 2);
                    }
                    continue;
                }
                if ((h % 1000u) < 7u) {
                    double phase = (double)((h >> 10) % 628u) * 0.01;
                    double rate = 0.5 + (double)((h >> 20) % 50u) * 0.01;
                    double tw = sin(t * rate + phase);
                    if (tw > -0.25) {
                        char ch = sky_star_set[(h >> 4) % 4u];
                        unsigned char fg = tw > 0.55 ? 3 : ((h & 8u) ? 5 : 2);
                        put_cell(g, col, row, ch, fg);
                    }
                }
                continue;
            }

            double depth = (y - horizon) / (1.0 - horizon);
            if (depth > 1.0) depth = 1.0;
            double wave = sin(x * 3.1 + t * 0.9 + y * 17.0)
                        + 0.6 * sin(x * 6.3 - t * 1.35 + y * 29.0)
                        + 0.4 * sin(x * 1.5 + t * 0.55 - y * 8.0);

            /* Shimmering moon reflection below the moon. */
            double wob = 0.035 * sin(y * 24.0 - t * 1.7);
            double halfw = moon_r * (0.62 + 0.16 * sin(t * 1.25 + y * 16.0));
            double rdx = fabs(x - (moon_x + wob));
            if (rdx < halfw) {
                double phase = (double)((h >> 6) % 100u) * 0.07;
                double shim = sin(t * 2.1 + y * 42.0 + phase);
                double p = (1.0 - rdx / halfw) * 0.9 + 0.25;
                if (shim > -0.15 && dith < p) {
                    char ch = '-';
                    if (shim > 0.55) ch = (h & 1u) ? '*' : '~';
                    else if (shim > 0.10) ch = '=';
                    unsigned char fg = depth < 0.30 ? 13 : (depth < 0.68 ? 3 : 2);
                    put_cell(g, col, row, ch, fg);
                    continue;
                }
            }

            /* Sea waves: dense and bright near the horizon, dim and sparse deep. */
            double density = 0.92 - 0.62 * depth;
            if (dith > density) {
                if (depth > 0.5 && dith > density + 0.22 && ((h >> 3) % 100u) < 8u) {
                    put_cell(g, col, row, '.', 1);
                }
                continue;
            }
            char ch;
            if (wave > 1.15) ch = '^';
            else if (wave > 0.40) ch = '*';
            else if (wave > -0.25) ch = '~';
            else if (wave > -0.85) ch = '=';
            else ch = '-';
            unsigned char fg;
            if (depth < 0.10) fg = wave > 1.15 ? 13 : 5;
            else if (depth < 0.30) fg = wave > 0.70 ? 5 : 6;
            else if (depth < 0.58) fg = wave > 0.90 ? 5 : 2;
            else fg = wave > 0.60 ? 2 : 1;
            put_cell(g, col, row, ch, fg);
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
    double cx[3];
    for (int k = 0; k < 3; k++) {
        double kd = (double)k;
        cx[k] = aspect * (0.20 + 0.30 * kd)
              + aspect * 0.075 * sin(t * 0.19 + kd * 2.1)
              + 0.04 * sin(t * 0.47 + kd * 1.3);
    }

    for (int row = 0; row < rows; row++) {
        double y = ((double)row + 0.5) / (double)rows;
        /* Row-constant ribbon parameters (keeps the per-cell math to one sin). */
        double sway[3], halfw[3], drop[3], shimmer[3], fold_phase[3];
        for (int k = 0; k < 3; k++) {
            double kd = (double)k;
            sway[k] = cx[k]
                    + 0.055 * sin(y * 4.2 + t * 0.55 + kd * 1.9)
                    + 0.022 * sin(y * 9.5 - t * 0.85 + kd * 2.7);
            halfw[k] = 0.085 + 0.03 * sin(t * 0.21 + kd * 1.7) + 0.05 * y;
            drop[k] = 0.58 + 0.27 * sin(t * 0.16 + kd * 2.3);
            shimmer[k] = 0.84 + 0.16 * sin(t * 1.9 + y * 17.0 + kd * 1.3);
            fold_phase[k] = t * 1.15 + kd * 1.7 + 1.4 * sin(y * 5.0 + t * 0.4);
        }
        for (int col = 0; col < cols; col++) {
            double x = ((double)col + 0.5) / (double)cols * aspect;
            uint32_t h = hash_u32((uint32_t)col, (uint32_t)row, st->seed);
            double dith = hash_unit(h);
            double dwave = 0.045 * sin(x * 7.0 + t * 0.6);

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
                double fold = 0.60 + 0.40 * sin(x * 20.0 + fold_phase[k]);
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

    for (int row = 0; row < rows; row++) {
        for (int col = 0; col < cols; col++) {
            for (int layer = 0; layer < 3; layer++) {
                double fx = (double)col + 0.5 - t * speed[layer];
                double fy = (double)row + 0.5 - t * speed[layer] * 0.30;
                int ix = (int)floor(fx);
                int iy = (int)floor(fy);
                uint32_t lh = hash_u32((uint32_t)ix, (uint32_t)iy,
                                       st->seed + 0x9e37u * (uint32_t)(layer + 1));
                if ((double)(lh % 10000u) >= density[layer] * 10000.0) continue;
                double phase = (double)((lh >> 8) % 6283u) * 0.001;
                double tw = sin(t * (0.7 + 0.45 * (double)layer) + phase);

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
                    double py = ((double)row + 0.5) / (double)rows;
                    for (int col = 0; col < cols; col++) {
                        double px = ((double)col + 0.5) / (double)cols * aspect;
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
    const int cols = g->cols;
    const int rows = g->rows;
    const double t = st->t;
    const double cx = aspect * 0.5;
    const double cy = 0.5;
    static const char ramp[5] = { '.', ':', '+', '*', '#' };
    static const unsigned char ring_fg[3][2] = {
        { 5, 13 },  /* cyan */
        { 7, 14 },  /* magenta */
        { 4, 3 }    /* accent / text */
    };

    for (int row = 0; row < rows; row++) {
        double y = ((double)row + 0.5) / (double)rows;
        for (int col = 0; col < cols; col++) {
            double x = ((double)col + 0.5) / (double)cols * aspect;
            double dx = x - cx;
            double dy = y - cy;
            double r = sqrt(dx * dx + dy * dy);
            uint32_t h = hash_u32((uint32_t)col, (uint32_t)row, st->seed);
            double dith = hash_unit(h);

            if (r < 0.030) {
                put_cell(g, col, row, '@', 15);
                continue;
            }
            if (r < 0.058) {
                put_cell(g, col, row, r < 0.044 ? 'o' : '.', 13);
                continue;
            }

            double best = 0.0;
            int best_band = 0;
            for (int k = 0; k < 2; k++) {
                double spacing = k == 0 ? 0.155 : 0.235;
                double q = r / spacing - t * (0.34 - 0.13 * (double)k)
                         + (k == 0 ? 0.0 : 0.5);
                double fr = q - floor(q);
                double d = fabs(fr - 0.5);
                double halfw = 0.145;
                if (d >= halfw) continue;
                double v = 1.0 - d / halfw;
                double inten = v * v;
                double reach = 0.95 + 0.25 * (double)k;
                double fade = 1.0 - r / reach;
                if (fade <= 0.0) continue;
                inten *= fade * fade * 1.15;
                if (inten > best) {
                    best = inten;
                    best_band = (int)floor(q);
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
    switch (scene) {
    case 0: draw_tide(st, grid, aspect); break;
    case 1: draw_aurora(st, grid, aspect); break;
    case 2: draw_stars(st, grid, aspect); break;
    case 3: draw_pulse(st, grid, aspect); break;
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
