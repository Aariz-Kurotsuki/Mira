#include "live/live.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

static const char *REQUIRED_GLYPHS = " .: ,;!-~=+*#%@^/\\|_oOxvwsc`'()<>";

static void check_frame(const MiraGrid *g, int *nonempty_out, int *bad_out) {
    int nonempty = 0, bad = 0;
    for (int r = 0; r < g->rows; r++) {
        for (int c = 0; c < g->cols; c++) {
            const MiraCell *cell = &g->cur[r * g->cols + c];
            if (cell->fg > MIRA_LIVE_MAX_COLORS - 1) bad++;
            if (cell->ch == 0 || cell->ch == ' ') {
                if (cell->fg != 0) bad++;
                continue;
            }
            if (cell->fg < 1) bad++;
            if (mira_glyph_rows(cell->ch) == NULL) bad++;
            nonempty++;
        }
    }
    if (nonempty_out) *nonempty_out = nonempty;
    if (bad_out) *bad_out = bad;
}

static void test_scenes_meta(void) {
    CHECK(mira_live_scene_count() == 7);
    CHECK(mira_live_scene_info(-1) == NULL);
    CHECK(mira_live_scene_info(7) == NULL);
    CHECK(mira_live_scene_info(100) == NULL);
    const char *ids[7] = { "tide", "aurora", "stars", "pulse",
                           "kyoto", "neon", "orbit" };
    for (int i = 0; i < 7; i++) {
        const MiraSceneInfo *info = mira_live_scene_info(i);
        CHECK(info != NULL);
        if (info) {
            CHECK(info->id && strcmp(info->id, ids[i]) == 0);
            CHECK(info->name && info->name[0]);
            CHECK(info->description && info->description[0]);
        }
        CHECK(mira_live_scene_index(ids[i]) == i);
    }
    CHECK(mira_live_scene_index("unknown") == -1);
    CHECK(mira_live_scene_index("Tide") == -1);
    CHECK(mira_live_scene_index(NULL) == -1);
}

static void test_glyphs(void) {
    for (size_t i = 0; REQUIRED_GLYPHS[i]; i++) {
        char ch = REQUIRED_GLYPHS[i];
        if (ch == ' ') continue;
        const uint8_t *rows = mira_glyph_rows(ch);
        CHECK(rows != NULL);
        if (rows) {
            int any = 0;
            for (int y = 0; y < MIRA_GLYPH_H; y++) {
                CHECK((rows[y] & ~0x1Fu) == 0);
                if (rows[y]) any = 1;
            }
            CHECK(any);
        }
    }
    CHECK(mira_glyph_rows(' ') != NULL);
    CHECK(mira_glyph_rows('Z') == NULL);
    CHECK(mira_glyph_rows((char)1) == NULL);
    CHECK(mira_glyph_pick(NULL, 0) == ' ');
    CHECK(mira_glyph_pick("", 3) == ' ');
    CHECK(mira_glyph_pick("ZZ", 0) == ' ');
    CHECK(mira_glyph_pick(".*#", 0) == '.');
    CHECK(mira_glyph_pick(".*#", 1) == '*');
    CHECK(mira_glyph_pick(".*#", 2) == '#');
    CHECK(mira_glyph_pick(".*#", 3) == '.');
    CHECK(mira_glyph_pick("Z.*", 1) == '*');
}

static void test_colors(void) {
    MiraLiveColors def;
    memset(&def, 0xAA, sizeof(def));
    mira_live_colors_default(&def);
    CHECK(def.ncolors == 16);
    CHECK(def.colors[0] == 0x000000u);
    CHECK(def.colors[1] != def.colors[2]);
    CHECK(def.colors[2] != def.colors[0]);
    CHECK(def.colors[15] == 0xf5f7fau);
    for (int i = 0; i < 16; i++) CHECK((def.colors[i] & ~0xFFFFFFu) == 0);

    MiraLiveColors nullp;
    memset(&nullp, 0, sizeof(nullp));
    mira_live_colors_from_palette(NULL, &nullp);
    CHECK(nullp.ncolors == 16);
    CHECK(memcmp(&def, &nullp, sizeof(def)) == 0);

    MiraLiveColors untouched = def;
    mira_live_colors_from_palette(NULL, NULL);
    mira_live_colors_default(NULL);
    CHECK(memcmp(&def, &untouched, sizeof(def)) == 0);

    char bg_ok[] = "#112233";
    char muted_bad[] = "bad";
    char fg_ok[] = "#aabbcc";
    char bg_bad[] = "#zzzzzz";
    MiraPalette pal;
    memset(&pal, 0, sizeof(pal));
    pal.background = bg_ok;
    pal.muted = muted_bad;
    pal.foreground = fg_ok;
    pal.accent = NULL;
    MiraLiveColors custom;
    mira_live_colors_from_palette(&pal, &custom);
    CHECK(custom.ncolors == 16);
    CHECK(custom.colors[0] == 0x000000u);
    CHECK(custom.colors[3] == 0xaabbccu);
    CHECK(custom.colors[5] == def.colors[5]);
    pal.background = bg_bad;
    mira_live_colors_from_palette(&pal, &custom);
    CHECK(custom.colors[0] == 0x000000u);
}

static void test_scheme(void) {
    MiraLiveColors def, mono, mono2, auto_c, sentinel;
    mira_live_colors_default(&def);
    memset(&mono, 0xAA, sizeof(mono));
    mira_live_colors_mono(0u, 0u, &mono);
    CHECK(mono.ncolors == 16);
    uint32_t bg_l = mono.colors[0] & 0xffu;
    uint32_t fg_l = mono.colors[15] & 0xffu;
    CHECK(bg_l == 0u);
    CHECK(mono.colors[0] == 0x000000u);
    CHECK(fg_l >= 232u);
    int gray_ok = 1, asc_ok = 1;
    for (int i = 0; i < 16; i++) {
        uint32_t c = mono.colors[i];
        uint32_t r = (c >> 16) & 0xffu, g = (c >> 8) & 0xffu, b = c & 0xffu;
        if (r != g || g != b) gray_ok = 0;
        if ((c & ~0xFFFFFFu) != 0) gray_ok = 0;
        if (i > 0) {
            uint32_t prev = mono.colors[i - 1] & 0xffu;
            if (r <= prev) asc_ok = 0;
        }
    }
    CHECK(gray_ok);
    CHECK(asc_ok);

    /* Custom tints are converted to grayscale and clamped to a usable range. */
    MiraLiveColors custom;
    mira_live_colors_mono(0x101010u, 0xf0f0f0u, &custom);
    CHECK(custom.colors[0] == 0x101010u);
    CHECK(custom.colors[15] == 0xf0f0f0u);
    for (int i = 0; i < 16; i++) {
        uint32_t c = custom.colors[i];
        CHECK(((c >> 16) & 0xffu) == ((c >> 8) & 0xffu));
        CHECK(((c >> 8) & 0xffu) == (c & 0xffu));
    }
    mira_live_colors_mono(0xffffffu, 0x000000u, &custom);
    CHECK((custom.colors[0] & 0xffu) <= 28u);
    CHECK(((custom.colors[0] >> 16) & 0xffu) == (custom.colors[0] & 0xffu));
    CHECK((custom.colors[15] & 0xffu) >= 232u);
    mira_live_colors_mono(0x302010u, 0xc0a090u, &custom);
    CHECK(((custom.colors[0] >> 16) & 0xffu) == (custom.colors[0] & 0xffu));
    CHECK((custom.colors[0] & 0xffu) <= 28u);
    CHECK((custom.colors[15] & 0xffu) >= 232u);

    /* AUTO follows the palette / default; MONO ignores it. */
    char bg[] = "#ff0000";
    char fg[] = "#00ff00";
    char accent[] = "#0000ff";
    MiraPalette pal;
    memset(&pal, 0, sizeof(pal));
    pal.background = bg;
    pal.foreground = fg;
    pal.accent = accent;

    mira_live_colors_for_scheme(NULL, MIRA_LIVE_SCHEME_AUTO, &auto_c);
    CHECK(memcmp(&auto_c, &def, sizeof(def)) == 0);
    CHECK(memcmp(&auto_c, &mono, sizeof(mono)) != 0);

    MiraLiveColors from_pal, scheme_mono, scheme_auto;
    mira_live_colors_from_palette(&pal, &from_pal);
    mira_live_colors_for_scheme(&pal, MIRA_LIVE_SCHEME_AUTO, &scheme_auto);
    CHECK(memcmp(&scheme_auto, &from_pal, sizeof(from_pal)) == 0);
    mira_live_colors_for_scheme(&pal, MIRA_LIVE_SCHEME_MONO, &scheme_mono);
    CHECK(memcmp(&scheme_mono, &mono, sizeof(mono)) == 0);
    mira_live_colors_for_scheme(&pal, 99, &scheme_auto);
    CHECK(memcmp(&scheme_auto, &from_pal, sizeof(from_pal)) == 0);
    mira_live_colors_for_scheme(&pal, -3, &scheme_auto);
    CHECK(memcmp(&scheme_auto, &from_pal, sizeof(from_pal)) == 0);

    mira_live_colors_mono(1u, 2u, &mono2);
    CHECK(mono2.ncolors == 16);

    /* NULL safety. */
    memset(&sentinel, 0x55, sizeof(sentinel));
    MiraLiveColors keep = sentinel;
    mira_live_colors_mono(0u, 0u, NULL);
    mira_live_colors_for_scheme(NULL, MIRA_LIVE_SCHEME_AUTO, NULL);
    mira_live_colors_for_scheme(&pal, MIRA_LIVE_SCHEME_MONO, NULL);
    CHECK(memcmp(&sentinel, &keep, sizeof(keep)) == 0);

    /* Every scene renders in pure grayscale with the mono ramp. */
    MiraGrid g;
    CHECK(mira_grid_init(&g, 40, 15) == 0);
    if (g.cur) {
        int stride = g.cols * MIRA_CELL_W;
        size_t npix = (size_t)stride * (size_t)g.rows * MIRA_CELL_H;
        uint32_t *px = (uint32_t *)malloc(npix * sizeof(uint32_t));
        CHECK(px != NULL);
        if (px) {
            for (int scene = 0; scene < mira_live_scene_count(); scene++) {
                MiraLiveState st;
                mira_live_init(&st, scene, 77u);
                mira_live_step(&st, 0.7);
                mira_live_draw(&st, &g);
                mira_render_full(&g, &mono, px, stride);
                int gray = 1, alpha = 1;
                for (size_t i = 0; i < npix; i++) {
                    uint32_t p = px[i];
                    uint32_t r = (p >> 16) & 0xffu, gg = (p >> 8) & 0xffu, b = p & 0xffu;
                    if (r != gg || gg != b) gray = 0;
                    if ((p >> 24) != 0xFFu) alpha = 0;
                }
                CHECK(gray);
                CHECK(alpha);
            }
            free(px);
        }
        mira_grid_free(&g);
    }
}

static void test_grid(void) {
    MiraGrid g;
    CHECK(mira_grid_init(NULL, 10, 10) == -1);
    CHECK(mira_grid_init(&g, 0, 10) == -1);
    CHECK(mira_grid_init(&g, 10, 0) == -1);
    CHECK(mira_grid_init(&g, -3, 10) == -1);
    CHECK(mira_grid_init(&g, 2001, 10) == -1);
    CHECK(mira_grid_init(&g, 10, 2001) == -1);
    CHECK(mira_grid_init(&g, 1, 1) == 0);
    CHECK(g.cols == 1 && g.rows == 1 && g.cur && g.prev);
    if (g.cur) {
        CHECK(g.cur[0].ch == 0 && g.cur[0].fg == 0);
        g.cur[0].ch = 'x';
        g.cur[0].fg = 4;
        g.prev[0].ch = 'y';
        g.prev[0].fg = 2;
        mira_grid_sync(&g);
        CHECK(g.prev[0].ch == 'x' && g.prev[0].fg == 4);
        mira_grid_clear(&g);
        CHECK(g.cur[0].ch == 0 && g.cur[0].fg == 0);
        CHECK(g.prev[0].ch == 0 && g.prev[0].fg == 0);
    }
    mira_grid_free(&g);
    CHECK(g.cur == NULL && g.prev == NULL && g.cols == 0 && g.rows == 0);
    mira_grid_free(&g);
    mira_grid_free(NULL);
    mira_grid_clear(NULL);
    mira_grid_sync(NULL);
    CHECK(mira_grid_init(&g, 2000, 2000) == 0);
    CHECK(g.cur != NULL && g.prev != NULL);
    mira_grid_free(&g);
}

static void test_scene_output(void) {
    const int sizes[2][2] = { { 40, 15 }, { 120, 40 } };
    for (int scene = 0; scene < mira_live_scene_count(); scene++) {
        for (int s = 0; s < 2; s++) {
            int cols = sizes[s][0], rows = sizes[s][1];
            MiraGrid g;
            CHECK(mira_grid_init(&g, cols, rows) == 0);
            if (!g.cur) continue;
            MiraLiveState st;
            mira_live_init(&st, scene, 0xC0FFEEu + (uint32_t)scene);
            int total_nonempty = 0;
            for (int frame = 0; frame < 45; frame++) {
                mira_live_draw(&st, &g);
                int nonempty = 0, bad = 0;
                check_frame(&g, &nonempty, &bad);
                CHECK(bad == 0);
                if (nonempty <= 0) {
                    fprintf(stderr, "scene %d size %dx%d produced empty frame %d\n",
                            scene, cols, rows, frame);
                    failures++;
                }
                checks++;
                total_nonempty += nonempty;
                mira_live_step(&st, 0.18);
            }
            CHECK(total_nonempty > 0);
            mira_grid_free(&g);
        }
    }
}

static int grids_equal(const MiraGrid *a, const MiraGrid *b) {
    if (a->cols != b->cols || a->rows != b->rows) return 0;
    size_t n = (size_t)a->cols * (size_t)a->rows;
    for (size_t i = 0; i < n; i++) {
        if (a->cur[i].ch != b->cur[i].ch || a->cur[i].fg != b->cur[i].fg) return 0;
    }
    return 1;
}

static void test_determinism_and_time(void) {
    for (int scene = 0; scene < mira_live_scene_count(); scene++) {
        MiraGrid a, b;
        CHECK(mira_grid_init(&a, 60, 24) == 0);
        CHECK(mira_grid_init(&b, 60, 24) == 0);
        if (!a.cur || !b.cur) { mira_grid_free(&a); mira_grid_free(&b); continue; }
        MiraLiveState sa, sb;
        mira_live_init(&sa, scene, 424242u);
        mira_live_init(&sb, scene, 424242u);
        CHECK(sa.rng != 0 && sb.rng != 0);
        int same = 1;
        for (int i = 0; i < 25; i++) {
            mira_live_step(&sa, 0.17);
            mira_live_step(&sb, 0.17);
            mira_live_draw(&sa, &a);
            mira_live_draw(&sb, &b);
            if (!grids_equal(&a, &b)) same = 0;
            if ((i % 7) == 0) {
                CHECK(sa.shoot_active == sb.shoot_active);
                CHECK(sa.shoot_serial == sb.shoot_serial);
                CHECK(sa.rng == sb.rng);
            }
        }
        CHECK(same);

        /* Time changes the picture. */
        MiraGrid t0;
        CHECK(mira_grid_init(&t0, 60, 24) == 0);
        if (t0.cur) {
            MiraLiveState st;
            mira_live_init(&st, scene, 99u);
            mira_live_draw(&st, &t0);
            MiraGrid after;
            CHECK(mira_grid_init(&after, 60, 24) == 0);
            if (after.cur) {
                mira_live_step(&st, 0.2);
                mira_live_step(&st, 0.2);
                mira_live_draw(&st, &after);
                CHECK(!grids_equal(&t0, &after));
                mira_live_step(&st, 0.4);
                mira_live_draw(&st, &after);
                CHECK(!grids_equal(&t0, &after));
            }
            mira_grid_free(&after);
        }
        mira_grid_free(&t0);
        mira_grid_free(&a);
        mira_grid_free(&b);
    }

    /* Seed changes the stars scene. */
    MiraGrid s1, s2;
    CHECK(mira_grid_init(&s1, 60, 24) == 0);
    CHECK(mira_grid_init(&s2, 60, 24) == 0);
    if (s1.cur && s2.cur) {
        MiraLiveState a, b;
        int idx = mira_live_scene_index("stars");
        CHECK(idx >= 0);
        mira_live_init(&a, idx, 1u);
        mira_live_init(&b, idx, 2u);
        mira_live_draw(&a, &s1);
        mira_live_draw(&b, &s2);
        CHECK(!grids_equal(&s1, &s2));
    }
    mira_grid_free(&s1);
    mira_grid_free(&s2);

    /* dt clamping and NULL safety. */
    MiraLiveState st;
    mira_live_init(&st, 0, 5u);
    mira_live_step(&st, -1.0);
    CHECK(st.t == 0.0);
    mira_live_step(&st, 1000.0);
    CHECK(st.t > 0.249 && st.t < 0.251);
    mira_live_step(&st, 0.0);
    CHECK(st.t > 0.249 && st.t < 0.251);
    mira_live_step(NULL, 0.1);
    mira_live_init(NULL, 0, 1u);
    mira_live_draw(NULL, NULL);
}

static void test_shooting_star(void) {
    int scene = mira_live_scene_index("stars");
    MiraLiveState st;
    mira_live_init(&st, scene, 7u);
    int saw_active = 0;
    for (int i = 0; i < 200; i++) {
        mira_live_step(&st, 0.1);
        if (st.shoot_active) { saw_active = 1; break; }
    }
    CHECK(saw_active);
    CHECK(st.shoot_serial >= 1);
    CHECK(st.shoot_life > 0.0);
}

static void test_render(void) {
    const int cols = 40, rows = 15;
    int stride = cols * MIRA_CELL_W;
    size_t npix = (size_t)stride * (size_t)rows * MIRA_CELL_H;
    uint32_t *buf = (uint32_t *)malloc(npix * sizeof(uint32_t));
    uint32_t *buf_b = (uint32_t *)malloc(npix * sizeof(uint32_t));
    uint32_t *buf_c = (uint32_t *)malloc(npix * sizeof(uint32_t));
    CHECK(buf && buf_b && buf_c);
    if (!buf || !buf_b || !buf_c) {
        free(buf); free(buf_b); free(buf_c);
        return;
    }

    MiraLiveColors colors;
    mira_live_colors_default(&colors);
    uint32_t bg_px = 0xFF000000u | colors.colors[0];
    mira_render_prepare(&colors);

    /* Graceful handling of bad arguments. */
    MiraGrid empty;
    memset(&empty, 0, sizeof(empty));
    mira_render_full(NULL, &colors, buf, stride);
    mira_render_full(&empty, &colors, buf, stride);
    mira_render_full(&empty, NULL, buf, stride);
    mira_render_prepare(NULL);
    MiraDamage dmg[8];
    CHECK(mira_render_dirty(NULL, &colors, buf, stride, dmg, 8) == 0);
    CHECK(mira_render_dirty(&empty, &colors, buf, stride, dmg, 8) == 0);

    for (int scene = 0; scene < mira_live_scene_count(); scene++) {
        MiraGrid g;
        CHECK(mira_grid_init(&g, cols, rows) == 0);
        if (!g.cur) continue;
        MiraLiveState st;
        mira_live_init(&st, scene, 1234u);
        mira_live_step(&st, 0.6);
        mira_live_draw(&st, &g);

        memset(buf, 0, npix * sizeof(uint32_t));
        mira_render_full(&g, &colors, buf, stride);
        size_t alpha_bad = 0, bg_count = 0, other = 0;
        for (size_t i = 0; i < npix; i++) {
            if ((buf[i] >> 24) != 0xFFu) alpha_bad++;
            if (buf[i] == bg_px) bg_count++;
            else other++;
        }
        CHECK(alpha_bad == 0);
        CHECK(bg_count > 0);
        CHECK(other > 0);

        /* Stride larger than cols*6: only the first cols*6 pixels per row may be written. */
        int wide = stride + 12;
        size_t wide_npix = (size_t)wide * (size_t)rows * MIRA_CELL_H;
        uint32_t *wbuf = (uint32_t *)malloc(wide_npix * sizeof(uint32_t));
        CHECK(wbuf != NULL);
        if (wbuf) {
            for (size_t i = 0; i < wide_npix; i++) wbuf[i] = 0x12345678u;
            mira_render_full(&g, &colors, wbuf, wide);
            size_t guard_bad = 0;
            for (int py = 0; py < rows * MIRA_CELL_H; py++) {
                for (int px = stride; px < wide; px++) {
                    if (wbuf[(size_t)py * (size_t)wide + (size_t)px] != 0x12345678u) guard_bad++;
                }
            }
            CHECK(guard_bad == 0);
            free(wbuf);
        }

        /* Incremental dirty render equals a fresh full render. */
        mira_grid_sync(&g);
        memset(buf, 0, npix * sizeof(uint32_t));
        mira_render_full(&g, &colors, buf, stride);
        mira_live_step(&st, 0.25);
        mira_live_draw(&st, &g);
        memcpy(buf_b, buf, npix * sizeof(uint32_t));
        MiraDamage dm[512];
        int nd = mira_render_dirty(&g, &colors, buf_b, stride, dm, 512);
        mira_render_full(&g, &colors, buf_c, stride);
        CHECK(memcmp(buf_b, buf_c, npix * sizeof(uint32_t)) == 0);
        CHECK(nd > 0);
        CHECK(nd <= 512);
        int bounds_ok = 1;
        for (int i = 0; i < nd && i < 512; i++) {
            if (dm[i].x < 0 || dm[i].y < 0 || dm[i].w <= 0 || dm[i].h <= 0) bounds_ok = 0;
            if (dm[i].x + dm[i].w > stride || dm[i].y + dm[i].h > rows * MIRA_CELL_H) bounds_ok = 0;
        }
        CHECK(bounds_ok);

        /* No changes since the last dirty render and prev sync. */
        int nd2 = mira_render_dirty(&g, &colors, buf_b, stride, dm, 512);
        CHECK(nd2 == 0);
        CHECK(memcmp(buf_b, buf_c, npix * sizeof(uint32_t)) == 0);

        /* Tiny damage budget still repaints the whole changed frame. */
        mira_live_step(&st, 0.25);
        mira_live_draw(&st, &g);
        memcpy(buf_b, buf_c, npix * sizeof(uint32_t));
        int nd3 = mira_render_dirty(&g, &colors, buf_b, stride, dm, 1);
        CHECK(nd3 == 1 || nd3 == 0);
        mira_render_full(&g, &colors, buf_c, stride);
        CHECK(memcmp(buf_b, buf_c, npix * sizeof(uint32_t)) == 0);
        if (nd3 == 1) {
            CHECK(dm[0].x >= 0 && dm[0].y >= 0);
            CHECK(dm[0].x + dm[0].w <= stride && dm[0].y + dm[0].h <= rows * MIRA_CELL_H);
        }

        /* Alternating double buffers must each stay identical to a full render:
         * dirty cells are compared against the last frame written into that
         * specific buffer, not merely the previous frame. */
        {
            int ac = 37, ar = 19;
            int astride = ac * MIRA_CELL_W;
            size_t anpix = (size_t)astride * (size_t)(ar * MIRA_CELL_H);
            uint32_t *ab[2] = { (uint32_t *)malloc(anpix * sizeof(uint32_t)),
                                (uint32_t *)malloc(anpix * sizeof(uint32_t)) };
            uint32_t *afull = (uint32_t *)malloc(anpix * sizeof(uint32_t));
            MiraCell *snap[2] = { NULL, NULL };
            MiraGrid ag;
            MiraLiveState ast;
            CHECK(ab[0] && ab[1] && afull);
            CHECK(mira_grid_init(&ag, ac, ar) == 0);
            if (ab[0] && ab[1] && afull && ag.cur) {
                size_t ncell = (size_t)ac * (size_t)ar;
                snap[0] = (MiraCell *)malloc(ncell * sizeof(MiraCell));
                snap[1] = (MiraCell *)malloc(ncell * sizeof(MiraCell));
                CHECK(snap[0] && snap[1]);
                mira_live_init(&ast, scene, 777u);
                int identical = 1;
                for (int f = 0; f < 12; f++) {
                    int idx = f & 1;
                    mira_live_step(&ast, 0.05);
                    mira_live_draw(&ast, &ag);
                    mira_render_prepare(&colors);
                    MiraDamage adm[64];
                    if (f < 2 || !snap[idx]) {
                        mira_render_full(&ag, &colors, ab[idx], astride);
                    } else {
                        mira_render_dirty_against(&ag, snap[idx], &colors, ab[idx], astride, adm, 64);
                    }
                    if (snap[idx]) memcpy(snap[idx], ag.cur, ncell * sizeof(MiraCell));
                    mira_render_full(&ag, &colors, afull, astride);
                    if (memcmp(ab[idx], afull, anpix * sizeof(uint32_t)) != 0) identical = 0;
                }
                CHECK(identical);
            }
            free(snap[0]); free(snap[1]);
            free(ab[0]); free(ab[1]); free(afull);
            mira_grid_free(&ag);
        }

        /* Fullscreen-sized sanity render (227x85) for one frame. */
        if (scene == 0) {
            int fc = 227, fr = 85;
            int fs = fc * MIRA_CELL_W;
            size_t fn = (size_t)fs * (size_t)fr * MIRA_CELL_H;
            uint32_t *fbuf = (uint32_t *)malloc(fn * sizeof(uint32_t));
            MiraGrid fg;
            CHECK(fbuf != NULL);
            CHECK(mira_grid_init(&fg, fc, fr) == 0);
            if (fbuf && fg.cur) {
                MiraLiveState fst;
                mira_live_init(&fst, 0, 31337u);
                mira_live_step(&fst, 0.3);
                mira_live_draw(&fst, &fg);
                int *nb = NULL;
                mira_render_full(&fg, &colors, fbuf, fs);
                size_t bad_alpha = 0, nonbg = 0;
                for (size_t i = 0; i < fn; i++) {
                    if ((fbuf[i] >> 24) != 0xFFu) bad_alpha++;
                    if (fbuf[i] != bg_px) nonbg++;
                }
                (void)nb;
                CHECK(bad_alpha == 0);
                CHECK(nonbg > fn / 50);
            }
            mira_grid_free(&fg);
            free(fbuf);
        }

        mira_grid_free(&g);
    }

    free(buf);
    free(buf_b);
    free(buf_c);
}

int main(void) {
    test_scenes_meta();
    test_glyphs();
    test_colors();
    test_scheme();
    test_grid();
    test_scene_output();
    test_determinism_and_time();
    test_shooting_star();
    test_render();

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
