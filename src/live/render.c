#include "live/live.h"
#include "live/font_internal.h"

#include <string.h>

#define MIRA_TILE_W MIRA_CELL_W
#define MIRA_TILE_H MIRA_CELL_H
#define MIRA_TILE_PIXELS (MIRA_TILE_W * MIRA_TILE_H)
#define MIRA_GLYPH_LIMIT 64

/* Renderer tile cache (rebuilt by mira_render_prepare). */
static uint32_t m_tiles[MIRA_LIVE_MAX_COLORS][MIRA_GLYPH_LIMIT][MIRA_TILE_PIXELS];
static uint32_t m_blank_tile[MIRA_TILE_PIXELS];
static unsigned char m_glyph_index[256];
static uint32_t m_cached_colors[MIRA_LIVE_MAX_COLORS];
static int m_cached_ncolors = -1;
static int m_cache_valid = 0;

static uint32_t opaque_rgb(uint32_t rgb) {
    return 0xFF000000u | (rgb & 0x00FFFFFFu);
}

static void fill_blank_tile(uint32_t bg) {
    for (int i = 0; i < MIRA_TILE_PIXELS; i++) m_blank_tile[i] = bg;
}

static int ensure_cache(const MiraLiveColors *c) {
    if (!c) return 0;
    int nc = c->ncolors;
    if (nc < 1) nc = 1;
    if (nc > MIRA_LIVE_MAX_COLORS) nc = MIRA_LIVE_MAX_COLORS;
    if (m_cache_valid && m_cached_ncolors == nc &&
        memcmp(m_cached_colors, c->colors, sizeof(m_cached_colors)) == 0) {
        return 1;
    }

    memset(m_glyph_index, 0xFF, sizeof(m_glyph_index));
    uint32_t bg = opaque_rgb(c->colors[0]);
    fill_blank_tile(bg);

    size_t count = mira_glyph_entry_count;
    if (count > MIRA_GLYPH_LIMIT) count = MIRA_GLYPH_LIMIT;
    for (size_t gi = 0; gi < count; gi++) {
        unsigned char ch = (unsigned char)mira_glyph_entries[gi].ch;
        if (m_glyph_index[ch] == 0xFF) m_glyph_index[ch] = (unsigned char)gi;
    }

    for (int fg = 0; fg < MIRA_LIVE_MAX_COLORS; fg++) {
        uint32_t fgc = opaque_rgb(c->colors[fg]);
        for (size_t gi = 0; gi < count; gi++) {
            const uint8_t *rows = mira_glyph_entries[gi].rows;
            uint32_t *tile = m_tiles[fg][gi];
            for (int ty = 0; ty < MIRA_TILE_H; ty++) {
                for (int tx = 0; tx < MIRA_TILE_W; tx++) {
                    int on = 0;
                    if (tx < MIRA_GLYPH_W && ty < MIRA_GLYPH_H) {
                        if (rows[ty] & (uint8_t)(1u << (MIRA_GLYPH_W - 1 - tx))) on = 1;
                    }
                    tile[ty * MIRA_TILE_W + tx] = on ? fgc : bg;
                }
            }
        }
    }

    memcpy(m_cached_colors, c->colors, sizeof(m_cached_colors));
    m_cached_ncolors = nc;
    m_cache_valid = 1;
    return 1;
}

void mira_render_prepare(const MiraLiveColors *c) {
    if (!c) return;
    (void)ensure_cache(c);
}

static int cell_is_empty(const MiraCell *cell) {
    return cell->ch == 0 || cell->ch == ' ' || cell->fg == 0;
}

static const uint32_t *tile_for(const MiraCell *cell) {
    if (cell_is_empty(cell)) return m_blank_tile;
    unsigned char gi = m_glyph_index[(unsigned char)cell->ch];
    if (gi == 0xFF || gi >= MIRA_GLYPH_LIMIT) return m_blank_tile;
    int fg = cell->fg;
    if (fg < 1 || fg >= MIRA_LIVE_MAX_COLORS) return m_blank_tile;
    return m_tiles[fg][gi];
}

static void blit_tile(uint32_t *dst, int stride, int x, int y, const uint32_t *tile) {
    for (int ty = 0; ty < MIRA_TILE_H; ty++) {
        uint32_t *d = dst + (size_t)(y + ty) * (size_t)stride + (size_t)x;
        const uint32_t *s = tile + ty * MIRA_TILE_W;
        for (int tx = 0; tx < MIRA_TILE_W; tx++) d[tx] = s[tx];
    }
}

void mira_render_full(const MiraGrid *g, const MiraLiveColors *c, uint32_t *dst, int stride) {
    if (!g || !g->cur || !c || !dst) return;
    int cols = g->cols, rows = g->rows;
    if (cols < 1 || rows < 1) return;
    int px_w = cols * MIRA_CELL_W;
    if (stride < px_w) return;
    if (!ensure_cache(c)) return;

    uint32_t bg = opaque_rgb(c->colors[0]);
    size_t row_px = (size_t)rows * MIRA_CELL_H;
    for (int py = 0; py < (int)row_px; py++) {
        uint32_t *line = dst + (size_t)py * (size_t)stride;
        for (int px = 0; px < px_w; px++) line[px] = bg;
    }
    for (int r = 0; r < rows; r++) {
        const MiraCell *row = g->cur + (size_t)r * (size_t)cols;
        for (int col = 0; col < cols; col++) {
            if (cell_is_empty(&row[col])) continue;
            blit_tile(dst, stride, col * MIRA_CELL_W, r * MIRA_CELL_H, tile_for(&row[col]));
        }
    }
}

static int same_cell(const MiraCell *a, const MiraCell *b) {
    return a->ch == b->ch && a->fg == b->fg;
}

static void damage_add(MiraDamage *out, int *count, int max_damage,
                       int x, int y, int w, int h, int limit_w, int limit_h) {
    if (w <= 0 || h <= 0 || max_damage <= 0) return;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > limit_w) w = limit_w - x;
    if (y + h > limit_h) h = limit_h - y;
    if (w <= 0 || h <= 0) return;

    if (*count < max_damage) {
        out[*count].x = x;
        out[*count].y = y;
        out[*count].w = w;
        out[*count].h = h;
        (*count)++;
        return;
    }
    /* Budget exhausted: pair adjacent runs into compact bounding boxes so the
     * damage list stays small without collapsing into one huge rectangle. */
    int merged = 0;
    for (int i = 0; i < max_damage; i += 2) {
        MiraDamage box = out[i];
        if (i + 1 < max_damage) {
            MiraDamage *b = &out[i + 1];
            int x1 = box.x < b->x ? box.x : b->x;
            int y1 = box.y < b->y ? box.y : b->y;
            int x2a = box.x + box.w, y2a = box.y + box.h;
            int x2b = b->x + b->w, y2b = b->y + b->h;
            int x2 = x2a > x2b ? x2a : x2b;
            int y2 = y2a > y2b ? y2a : y2b;
            if (x2 > limit_w) x2 = limit_w;
            if (y2 > limit_h) y2 = limit_h;
            box.x = x1; box.y = y1; box.w = x2 - x1; box.h = y2 - y1;
        }
        out[merged++] = box;
    }
    *count = merged;
    if (*count < max_damage) {
        out[*count].x = x; out[*count].y = y;
        out[*count].w = w; out[*count].h = h;
        (*count)++;
    } else {
        /* Only possible for max_damage == 1: one box covers everything. */
        MiraDamage *box = &out[0];
        int x1 = box->x < x ? box->x : x;
        int y1 = box->y < y ? box->y : y;
        int x2a = box->x + box->w, y2a = box->y + box->h;
        int x2b = x + w, y2b = y + h;
        int x2 = x2a > x2b ? x2a : x2b;
        int y2 = y2a > y2b ? y2a : y2b;
        if (x2 > limit_w) x2 = limit_w;
        if (y2 > limit_h) y2 = limit_h;
        box->x = x1; box->y = y1; box->w = x2 - x1; box->h = y2 - y1;
    }
}

int mira_render_dirty_against(const MiraGrid *g, const MiraCell *base,
                              const MiraLiveColors *c, uint32_t *dst, int stride,
                              MiraDamage *out, int max_damage) {
    if (!g || !g->cur || !base || !c || !dst || !out || max_damage <= 0) return 0;
    int cols = g->cols, rows = g->rows;
    if (cols < 1 || rows < 1) return 0;
    int px_w = cols * MIRA_CELL_W;
    int px_h = rows * MIRA_CELL_H;
    if (stride < px_w) return 0;
    if (!ensure_cache(c)) return 0;

    int count = 0;
    for (int r = 0; r < rows; r++) {
        const MiraCell *cur_row = g->cur + (size_t)r * (size_t)cols;
        const MiraCell *prev_row = base + (size_t)r * (size_t)cols;
        int run_start = -1;
        int run_end = -1;
        for (int col = 0; col <= cols; col++) {
            int changed = 0;
            if (col < cols && !same_cell(&cur_row[col], &prev_row[col])) changed = 1;
            if (changed) {
                blit_tile(dst, stride, col * MIRA_CELL_W, r * MIRA_CELL_H, tile_for(&cur_row[col]));
                if (run_start < 0) run_start = col;
                run_end = col;
            } else if (run_start >= 0) {
                damage_add(out, &count, max_damage,
                           run_start * MIRA_CELL_W, r * MIRA_CELL_H,
                           (run_end - run_start + 1) * MIRA_CELL_W, MIRA_CELL_H,
                           px_w, px_h);
                run_start = -1;
                run_end = -1;
            }
        }
    }
    return count;
}

int mira_render_dirty(MiraGrid *g, const MiraLiveColors *c, uint32_t *dst, int stride,
                      MiraDamage *out, int max_damage) {
    if (!g || !g->cur || !g->prev) return 0;
    int n = mira_render_dirty_against(g, g->prev, c, dst, stride, out, max_damage);
    if (g->cols > 0 && g->rows > 0) {
        memcpy(g->prev, g->cur, (size_t)g->cols * (size_t)g->rows * sizeof(MiraCell));
    }
    return n;
}
