#include "ui/mira_ui.h"
#include "live/live.h"

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <gio/gio.h>
#include <gtk/gtk.h>

#define PREVIEW_COLS 48
#define PREVIEW_ROWS 18
#define PREVIEW_W (PREVIEW_COLS * MIRA_CELL_W)
#define PREVIEW_H (PREVIEW_ROWS * MIRA_CELL_H)
#define HERO_COLS 40
#define HERO_ROWS 15
#define HERO_W (HERO_COLS * MIRA_CELL_W)
#define HERO_H (HERO_ROWS * MIRA_CELL_H)
#define PREVIEW_INTERVAL_MS 250
#define LIVE_FPS 24

typedef struct {
    char *path;
    GtkWidget *button;
    GtkWidget *image;
    GtkWidget *badge;
} WallCard;

typedef struct {
    char *theme;
    GtkWidget *button;
} FilterPill;

typedef struct MiraApp MiraApp;

typedef struct {
    MiraApp *app;
    int scene;
    MiraGrid grid;
    MiraLiveState st;
    uint32_t *px;
    GdkPixbuf *pbuf;
    GtkWidget *button;
    GtkWidget *image;
    GtkWidget *badge;
    GtkWidget *cta;
    double last_tick;
    int have_grid;
} LiveCard;

struct MiraApp {
    MiraConfig cfg;
    MiraWallpaperList walls;
    MiraPalette palette;
    MiraLiveColors live_colors;
    GPtrArray *cards;       /* WallCard* */
    GPtrArray *pills;       /* FilterPill* */
    GPtrArray *live_cards;  /* LiveCard* */
    GThreadPool *thumb_pool;
    GtkCssProvider *css;
    GtkWidget *window;
    GtkWidget *stack;
    GtkWidget *search;
    GtkWidget *status_label;
    GtkWidget *live_btn;
    GtkWidget *wall_btn;
    GtkWidget *wall_flow;
    GtkWidget *filter_bar;
    GtkWidget *active_preview;
    GtkWidget *active_frame;
    GtkWidget *active_name;
    GtkWidget *active_meta;
    GtkWidget *active_chip;
    GtkWidget *stop_live_btn;
    GtkWidget *header_theme;
    GtkWidget *scheme_auto_btn;
    GtkWidget *scheme_mono_btn;
    int scheme;             /* 0 = theme colours (auto), 1 = black & white (mono) */
    char *active_path;
    char *view;             /* "home" (live picker) or "wallpapers" */
    char *filter_theme;     /* NULL = all */
    char *search_text;
    char *last_action;
    char *live_scene;       /* running live scene id or NULL */
    int live_running;
    int applying;
    int wall_thumbs_started;
    guint preview_timer;
    gint64 last_tick_us;
    /* Animated preview of the running live scene in the hero panel. */
    MiraGrid active_grid;
    MiraLiveState active_st;
    uint32_t *active_px;
    GdkPixbuf *active_pbuf;
    int active_have_grid;
    int active_scene;
};

enum { WORK_APPLY = 0, WORK_LIVE = 1, WORK_STOP_LIVE = 2 };

static void mira_ui_show_view(MiraApp *app, const char *view);
static void live_card_render(LiveCard *c);
static void app_live_preview_ensure(MiraApp *app);
static void app_live_preview_free(MiraApp *app);
static void app_live_preview_render(MiraApp *app);

/* ------------------------------------------------------------------ */
/* Small helpers                                                       */
/* ------------------------------------------------------------------ */

static const char *safe(const char *s) { return s ? s : ""; }

static char *casefold(const char *s) {
    if (!s) return g_strdup("");
    return g_utf8_casefold(s, -1);
}

static gboolean contains_ci(const char *haystack_key, const char *needle_key) {
    if (!needle_key || !needle_key[0]) return TRUE;
    if (!haystack_key) return FALSE;
    return strstr(haystack_key, needle_key) != NULL;
}

static void free_wall_card(gpointer p) {
    WallCard *c = p;
    if (!c) return;
    g_free(c->path);
    g_free(c);
}

static void free_pill(gpointer p) {
    FilterPill *f = p;
    if (!f) return;
    g_free(f->theme);
    g_free(f);
}

static void free_live_card(gpointer p) {
    LiveCard *c = p;
    if (!c) return;
    if (c->have_grid) mira_grid_free(&c->grid);
    if (c->pbuf) g_object_unref(c->pbuf);
    g_free(c->px);
    g_free(c);
}

/* ------------------------------------------------------------------ */
/* Thumbnails (disk cache + one background worker)                     */
/* ------------------------------------------------------------------ */

static uint64_t fnv1a(const char *s) {
    uint64_t h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= (uint64_t)*p;
        h *= 1099511628211ULL;
    }
    return h;
}

static char *thumb_cache_path(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) return NULL;
    char *dir = mira_cache_dir();
    if (!dir) return NULL;
    char *thumbs = mira_path_join(dir, "thumbs");
    free(dir);
    if (!thumbs) return NULL;
    uint64_t h = fnv1a(path);
    char *name = g_strdup_printf("%016llx-%llx-%llx-240x135.png",
                                 (unsigned long long)h,
                                 (unsigned long long)st.st_mtime,
                                 (unsigned long long)st.st_size);
    char *out = mira_path_join(thumbs, name);
    g_free(name);
    free(thumbs);
    return out;
}

static GdkPixbuf *placeholder_pixbuf(int w, int h, const char *hex) {
    guint32 r = 0x30, g = 0x33, b = 0x40;
    if (hex && hex[0] == '#' && strlen(hex) == 7) {
        unsigned int rr = 0, gg = 0, bb = 0;
        if (sscanf(hex + 1, "%02x%02x%02x", &rr, &gg, &bb) == 3) {
            r = rr; g = gg; b = bb;
        }
    }
    GdkPixbuf *pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, w, h);
    if (!pb) return NULL;
    guint32 pixel = (r << 24) | (g << 16) | (b << 8) | 0xff;
    gdk_pixbuf_fill(pb, pixel);
    return pb;
}

typedef struct {
    char *src;
    char *cache;
    GtkWidget *image;
} ThumbJob;

typedef struct {
    GtkWidget *image;
    GdkPixbuf *pixbuf;
} ThumbDone;

static gboolean thumb_done_idle(gpointer data) {
    ThumbDone *d = data;
    if (d->pixbuf && d->image && GTK_IS_IMAGE(d->image)) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(d->image), d->pixbuf);
    }
    if (d->pixbuf) g_object_unref(d->pixbuf);
    if (d->image) g_object_unref(d->image);
    g_free(d);
    return G_SOURCE_REMOVE;
}

static void thumb_worker(gpointer data, gpointer user_data) {
    (void)user_data;
    ThumbJob *job = data;
    GError *err = NULL;
    GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(job->src, 240, 135, TRUE, &err);
    if (err) g_clear_error(&err);
    if (pb && job->cache) {
        char *tmp = g_strdup_printf("%s.tmp.%ld", job->cache, (long)getpid());
        if (gdk_pixbuf_save(pb, tmp, "png", &err, NULL)) {
            if (rename(tmp, job->cache) != 0) remove(tmp);
        } else {
            remove(tmp);
            if (err) g_clear_error(&err);
        }
        g_free(tmp);
    }
    ThumbDone *done = g_new0(ThumbDone, 1);
    done->image = job->image; /* ref transferred */
    done->pixbuf = pb;
    g_idle_add(thumb_done_idle, done);
    g_free(job->src);
    g_free(job->cache);
    g_free(job);
}

static void request_thumb(MiraApp *app, GtkWidget *image, const char *path) {
    if (!app || !image || !path || !path[0]) return;
    GdkPixbuf *cached = NULL;
    char *cache = thumb_cache_path(path);
    if (cache && mira_path_is_regular(cache)) {
        cached = gdk_pixbuf_new_from_file(cache, NULL);
    }
    if (cached) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(image), cached);
        g_object_unref(cached);
        g_free(cache);
        return;
    }
    if (!cache) {
        GdkPixbuf *ph = placeholder_pixbuf(240, 135, app->palette.surface_high);
        if (ph) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(image), ph);
            g_object_unref(ph);
        }
        return;
    }
    char *dir = g_path_get_dirname(cache);
    if (dir) {
        mira_mkdir_p(dir, 0700);
        g_free(dir);
    }
    ThumbJob *job = g_new0(ThumbJob, 1);
    job->src = g_strdup(path);
    job->cache = cache; /* takes ownership */
    job->image = g_object_ref(image);
    if (!app->thumb_pool) {
        app->thumb_pool = g_thread_pool_new(thumb_worker, NULL, 1, FALSE, NULL);
    }
    if (!app->thumb_pool || !g_thread_pool_push(app->thumb_pool, job, NULL)) {
        if (app->thumb_pool) g_thread_pool_free(app->thumb_pool, TRUE, TRUE);
        app->thumb_pool = NULL;
        g_object_unref(job->image);
        g_free(job->src);
        g_free(job->cache);
        g_free(job);
    }
}

/* ------------------------------------------------------------------ */
/* Live state + status publishing                                      */
/* ------------------------------------------------------------------ */

static void app_theme_for_active(MiraApp *app, char **theme_out, char **variant_out) {
    *theme_out = NULL;
    *variant_out = NULL;
    if (!app->active_path) return;
    char *v = NULL;
    char *t = mira_theme_for_path(app->active_path, app->cfg.wallpaper_dir, &v);
    *theme_out = t;
    *variant_out = v;
}

static void app_reload_live_state(MiraApp *app) {
    int running = mira_live_running();
    app->live_running = running;
    if (running) {
        char *scene = mira_status_live_scene();
        if (!app->live_scene || !app->live_scene[0] || (scene && scene[0])) {
            g_free(app->live_scene);
            app->live_scene = scene ? scene : g_strdup("");
            scene = NULL;
        }
        g_free(scene);
    } else {
        g_free(app->live_scene);
        app->live_scene = NULL;
    }
}

static void app_write_status(MiraApp *app) {
    if (!app || !app->window) return;
    MiraStatus st;
    memset(&st, 0, sizeof(st));
    st.present = 1;
    st.wallpaper = safe(app->active_path);
    char *theme = NULL, *variant = NULL;
    app_theme_for_active(app, &theme, &variant);
    st.theme = safe(theme);
    st.variant = safe(variant);
    st.count = app->walls.count;
    st.view = safe(app->view);
    st.state = app->applying ? "applying" : (app->live_running ? "live" : "idle");
    st.live_scene = app->live_running ? safe(app->live_scene) : "";
    st.scheme = app->scheme ? "mono" : "auto";
    st.last_action = safe(app->last_action);
    st.updated = (long)time(NULL);
    mira_status_write(&st);
    free(theme);
    free(variant);
}

static void set_status(MiraApp *app, const char *msg) {
    if (!app) return;
    g_free(app->last_action);
    app->last_action = g_strdup(msg ? msg : "");
    if (app->status_label) gtk_label_set_text(GTK_LABEL(app->status_label), safe(msg));
}

/* ------------------------------------------------------------------ */
/* Palette-driven CSS                                                  */
/* ------------------------------------------------------------------ */

static void app_apply_css(MiraApp *app) {
    MiraPalette *p = &app->palette;
    const char *bg = safe(p->background);
    const char *surface = safe(p->surface);
    const char *container = safe(p->surface_container);
    const char *high = safe(p->surface_high);
    const char *fg = safe(p->foreground);
    const char *muted = safe(p->muted);
    const char *outline = safe(p->outline);
    const char *accent = safe(p->accent);
    const char *accent_fg = safe(p->accent_fg);
    const char *red = safe(p->red);
    const char *cyan = safe(p->cyan);

    GString *s = g_string_new(NULL);
    g_string_append_printf(s, "* { font-family: 'Inter', 'Noto Sans', 'Cantarell', 'DejaVu Sans', sans-serif; font-size: 13px; }\n");
    g_string_append_printf(s, "window { background-color: %s; color: %s; }\n", bg, fg);
    g_string_append_printf(s, ".mira-root { background-color: %s; background-image: linear-gradient(145deg, %s, %s); color: %s; }\n", bg, bg, surface, fg);
    g_string_append_printf(s, ".sidebar { background-color: %s; border-right: 1px solid %s; }\n", surface, outline);
    g_string_append_printf(s, ".brand-mark { background-color: %s; background-image: linear-gradient(135deg, %s, %s); color: %s; border-radius: 13px; padding: 7px 11px; font-size: 20px; font-weight: 800; }\n", accent, accent, cyan, accent_fg);
    g_string_append_printf(s, ".brand { font-size: 24px; font-weight: 800; color: %s; letter-spacing: -0.4px; }\n", fg);
    g_string_append_printf(s, ".brand-sub { font-size: 9px; font-weight: 800; color: %s; letter-spacing: 2.4px; }\n", accent);
    g_string_append_printf(s, ".nav-btn { background: transparent; background-image: none; border: none; box-shadow: none; padding: 10px 12px; border-radius: 12px; color: %s; font-weight: 600; }\n", muted);
    g_string_append_printf(s, ".nav-btn:hover { background-color: %s; color: %s; }\n", container, fg);
    g_string_append_printf(s, ".nav-btn.active { background-color: %s; background-image: linear-gradient(135deg, %s, %s); color: %s; }\n", accent, accent, cyan, accent_fg);
    g_string_append_printf(s, ".side-meta { font-size: 10px; color: %s; }\n", muted);
    g_string_append_printf(s, ".topbar { background: transparent; }\n");
    g_string_append_printf(s, ".search { background-color: %s; background-image: none; border: 1px solid %s; border-radius: 999px; padding: 7px 16px; color: %s; min-height: 22px; }\n", container, outline, fg);
    g_string_append_printf(s, ".search:focus { border-color: %s; background-color: %s; }\n", accent, surface);
    g_string_append_printf(s, ".chip { background-color: %s; color: %s; border: 1px solid %s; border-radius: 999px; padding: 5px 12px; font-size: 11px; font-weight: 700; }\n", container, fg, outline);
    g_string_append_printf(s, ".chip.chip-live { background-color: %s; background-image: linear-gradient(135deg, %s, %s); color: %s; border-color: %s; }\n", accent, accent, cyan, accent_fg, accent);
    g_string_append_printf(s, ".chip-soft { background-color: %s; color: %s; border: 1px solid %s; border-radius: 999px; padding: 4px 10px; font-size: 10px; font-weight: 700; }\n", high, fg, outline);
    g_string_append_printf(s, ".close-btn { background: transparent; background-image: none; border: 1px solid %s; box-shadow: none; color: %s; font-size: 13px; font-weight: 700; min-width: 32px; min-height: 32px; padding: 0; border-radius: 999px; }\n", outline, muted);
    g_string_append_printf(s, ".close-btn:hover { background-color: %s; border-color: %s; color: %s; }\n", container, accent, fg);
    g_string_append_printf(s, ".eyebrow { font-size: 10px; font-weight: 800; color: %s; letter-spacing: 2.0px; }\n", accent);
    g_string_append_printf(s, ".page-title { font-size: 28px; font-weight: 800; color: %s; letter-spacing: -0.5px; }\n", fg);
    g_string_append_printf(s, ".hero-title { font-size: 23px; font-weight: 800; color: %s; letter-spacing: -0.3px; }\n", fg);
    g_string_append_printf(s, ".subtitle { font-size: 13px; color: %s; }\n", muted);
    g_string_append_printf(s, ".section-title { font-size: 10px; font-weight: 800; color: %s; letter-spacing: 1.8px; }\n", muted);
    g_string_append_printf(s, ".muted { color: %s; }\n", muted);
    g_string_append_printf(s, ".accent { color: %s; }\n", accent);
    g_string_append_printf(s, ".panel { background-color: %s; background-image: linear-gradient(135deg, %s, %s); border: 1px solid %s; border-radius: 20px; padding: 16px; }\n", surface, surface, container, outline);
    g_string_append_printf(s, ".quick-panel { background-color: %s; border: 1px solid %s; border-radius: 16px; padding: 14px; }\n", surface, outline);
    g_string_append_printf(s, ".preview-frame { background-color: #000000; border: 1px solid %s; border-radius: 14px; padding: 4px; }\n", outline);
    g_string_append_printf(s, ".segmented { background-color: %s; border: 1px solid %s; border-radius: 999px; padding: 3px; }\n", container, outline);
    g_string_append_printf(s, ".seg-btn { background: transparent; background-image: none; border: none; box-shadow: none; border-radius: 999px; padding: 5px 13px; color: %s; font-weight: 700; font-size: 12px; }\n", muted);
    g_string_append_printf(s, ".seg-btn:hover { color: %s; }\n", fg);
    g_string_append_printf(s, ".seg-btn.active { background-color: %s; background-image: linear-gradient(135deg, %s, %s); color: %s; }\n", accent, accent, cyan, accent_fg);
    g_string_append_printf(s, ".action-btn { background-color: %s; background-image: none; border: 1px solid %s; border-radius: 12px; padding: 8px 13px; color: %s; font-weight: 600; }\n", container, outline, fg);
    g_string_append_printf(s, ".action-btn:hover { background-color: %s; border-color: %s; color: %s; }\n", high, accent, fg);
    g_string_append_printf(s, ".action-btn:disabled { color: %s; border-color: %s; background-color: %s; }\n", outline, outline, surface);
    g_string_append_printf(s, ".primary-btn { background-color: %s; background-image: linear-gradient(135deg, %s, %s); border: none; border-radius: 12px; padding: 9px 16px; color: %s; font-weight: 700; }\n", accent, accent, cyan, accent_fg);
    g_string_append_printf(s, ".primary-btn:hover { background-image: linear-gradient(135deg, %s, %s); }\n", cyan, accent);
    g_string_append_printf(s, ".pill { background-color: %s; background-image: none; border: 1px solid %s; border-radius: 999px; padding: 5px 14px; color: %s; font-weight: 600; font-size: 12px; }\n", container, outline, muted);
    g_string_append_printf(s, ".pill:hover { border-color: %s; color: %s; }\n", accent, fg);
    g_string_append_printf(s, ".pill.active { background-color: %s; color: %s; border-color: %s; }\n", accent, accent_fg, accent);
    g_string_append_printf(s, ".wall-btn { background-color: %s; background-image: none; border: 1px solid %s; border-radius: 16px; padding: 8px; color: %s; box-shadow: none; }\n", surface, outline, fg);
    g_string_append_printf(s, ".wall-btn:hover { border-color: %s; background-color: %s; }\n", accent, container);
    g_string_append_printf(s, ".wall-btn.is-active { border: 2px solid %s; }\n", accent);
    g_string_append_printf(s, ".wall-name { font-weight: 600; font-size: 12px; color: %s; }\n", fg);
    g_string_append_printf(s, ".wall-meta { font-size: 10px; color: %s; }\n", muted);
    g_string_append_printf(s, ".badge { background-color: %s; color: %s; border-radius: 999px; padding: 3px 9px; font-size: 9px; font-weight: 800; letter-spacing: 0.8px; }\n", accent, accent_fg);
    g_string_append_printf(s, ".live-card { background-color: %s; background-image: none; border: 1px solid %s; border-radius: 18px; padding: 12px; color: %s; box-shadow: none; }\n", surface, outline, fg);
    g_string_append_printf(s, ".live-card:hover { border-color: %s; background-color: %s; }\n", accent, container);
    g_string_append_printf(s, ".live-card.is-active { border: 2px solid %s; background-color: %s; }\n", accent, container);
    g_string_append_printf(s, ".live-title { font-weight: 700; font-size: 15px; color: %s; }\n", fg);
    g_string_append_printf(s, ".live-desc { font-size: 12px; color: %s; }\n", muted);
    g_string_append_printf(s, ".live-cta { font-weight: 700; font-size: 12px; color: %s; }\n", accent);
    g_string_append_printf(s, ".status-bar { background-color: %s; border-top: 1px solid %s; color: %s; padding: 7px 20px; font-size: 11px; }\n", surface, outline, muted);
    g_string_append_printf(s, ".error { color: %s; }\n", red);
    g_string_append_printf(s, ".hint { font-size: 11px; color: %s; }\n", muted);
    g_string_append_printf(s, "scrollbar { background: transparent; border: none; }\n");
    g_string_append_printf(s, "scrollbar slider { background-color: %s; border-radius: 6px; min-width: 6px; min-height: 6px; }\n", outline);

    if (!app->css) {
        app->css = gtk_css_provider_new();
        gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),
            GTK_STYLE_PROVIDER(app->css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    }
    GError *err = NULL;
    if (!gtk_css_provider_load_from_data(app->css, s->str, -1, &err)) {
        if (err) {
            g_warning("atlas-bg: CSS error: %s", err->message);
            g_clear_error(&err);
        }
    }
    g_string_free(s, TRUE);
}

/* ------------------------------------------------------------------ */
/* Cards, pills, active markers                                        */
/* ------------------------------------------------------------------ */

static void wall_card_set_active(WallCard *card, int active) {
    if (!card) return;
    GtkStyleContext *ctx = gtk_widget_get_style_context(card->button);
    if (active) gtk_style_context_add_class(ctx, "is-active");
    else gtk_style_context_remove_class(ctx, "is-active");
    gtk_widget_set_visible(card->badge, active ? TRUE : FALSE);
}

static void refresh_active_markers(MiraApp *app) {
    for (guint i = 0; i < app->cards->len; i++) {
        WallCard *c = g_ptr_array_index(app->cards, i);
        int active = !app->live_running && app->active_path && strcmp(c->path, app->active_path) == 0;
        wall_card_set_active(c, active);
    }
}

static void refresh_live_markers(MiraApp *app) {
    for (guint i = 0; i < app->live_cards->len; i++) {
        LiveCard *c = g_ptr_array_index(app->live_cards, i);
        const MiraSceneInfo *info = mira_live_scene_info(c->scene);
        int active = app->live_running && info && app->live_scene && strcmp(app->live_scene, info->id) == 0;
        GtkStyleContext *ctx = gtk_widget_get_style_context(c->button);
        if (active) gtk_style_context_add_class(ctx, "is-active");
        else gtk_style_context_remove_class(ctx, "is-active");
        if (c->badge) gtk_widget_set_visible(c->badge, active ? TRUE : FALSE);
        if (c->cta) gtk_label_set_text(GTK_LABEL(c->cta), active ? "Running now" : "Apply live  →");
    }
}

static void refresh_now_panel(MiraApp *app) {
    if (!app) return;
    if (app->live_running) {
        int idx = app->live_scene ? mira_live_scene_index(app->live_scene) : -1;
        const MiraSceneInfo *info = idx >= 0 ? mira_live_scene_info(idx) : NULL;
        if (app->active_chip) {
            gtk_label_set_text(GTK_LABEL(app->active_chip), "LIVE NOW");
            gtk_style_context_add_class(gtk_widget_get_style_context(app->active_chip), "chip-live");
        }
        if (app->active_name) gtk_label_set_text(GTK_LABEL(app->active_name), info ? info->name : "Live animation");
        if (app->active_meta) gtk_label_set_text(GTK_LABEL(app->active_meta), info ? info->description : "The animated glyph background is running.");
        app_live_preview_ensure(app);
        if (app->active_frame) gtk_widget_set_visible(app->active_frame, app->active_have_grid ? TRUE : FALSE);
        if (app->active_preview) gtk_widget_set_visible(app->active_preview, app->active_have_grid ? TRUE : FALSE);
    } else {
        if (app->active_chip) {
            gtk_label_set_text(GTK_LABEL(app->active_chip), "NOW SHOWING");
            gtk_style_context_remove_class(gtk_widget_get_style_context(app->active_chip), "chip-live");
        }
        app_live_preview_free(app);
        if (app->active_frame) gtk_widget_set_visible(app->active_frame, TRUE);
        if (app->active_preview) gtk_widget_set_visible(app->active_preview, TRUE);
        if (app->active_name) {
            const char *base = NULL;
            if (app->active_path) {
                base = strrchr(app->active_path, '/');
                base = (base && base[1]) ? base + 1 : app->active_path;
            }
            gtk_label_set_text(GTK_LABEL(app->active_name), base ? base : "No wallpaper selected");
        }
        if (app->active_meta) {
            if (app->active_path) {
                char *t = NULL, *v = NULL;
                app_theme_for_active(app, &t, &v);
                char *meta = g_strdup_printf("%s / %s — pick a style above to make it live.",
                                             (t && t[0]) ? t : "library", (v && v[0]) ? v : "default");
                gtk_label_set_text(GTK_LABEL(app->active_meta), meta);
                g_free(meta);
                free(t);
                free(v);
            } else {
                gtk_label_set_text(GTK_LABEL(app->active_meta), "Pick a style above or choose a static image from the gallery.");
            }
        }
    }
    if (app->stop_live_btn) gtk_widget_set_sensitive(app->stop_live_btn, app->live_running ? TRUE : FALSE);
}

static void update_header_theme(MiraApp *app) {
    if (!app || !app->header_theme) return;
    char *t = NULL, *v = NULL;
    app_theme_for_active(app, &t, &v);
    char *txt = g_strdup_printf("%s · %s", (t && t[0]) ? t : "mira", (v && v[0]) ? v : "default");
    gtk_label_set_text(GTK_LABEL(app->header_theme), txt);
    g_free(txt);
    free(t);
    free(v);
}

/* ------------------------------------------------------------------ */
/* Background work: apply static, apply live, stop live                */
/* ------------------------------------------------------------------ */

typedef struct {
    MiraApp *app;
    int mode;
    int scheme;
    char *path;
    char *scene;
} WorkJob;

typedef struct {
    MiraApp *app;
    int mode;
    char *path;
    char *scene;
    char *msg;
    int rc;
} WorkResult;

static int spawn_live_detached(const char *scene, int scheme) {
    if (!scene || !scene[0]) return -1;
    char self[1024];
    ssize_t n = readlink("/proc/self/exe", self, sizeof(self) - 1);
    if (n <= 0 || n >= (ssize_t)sizeof(self) - 1) {
        snprintf(self, sizeof(self), "atlas-bg");
    } else {
        self[n] = '\0';
    }
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        setsid();
        int dn = open("/dev/null", O_RDWR);
        if (dn >= 0) {
            dup2(dn, STDIN_FILENO);
            dup2(dn, STDOUT_FILENO);
            dup2(dn, STDERR_FILENO);
            if (dn > 2) close(dn);
        }
        execl(self, "atlas-bg", "--live", "--scene", scene, "--fps", "24",
              "--scheme", scheme ? "mono" : "auto", (char *)NULL);
        _exit(127);
    }
    return 0;
}

static void adopt_wallpaper(MiraApp *app, const char *path) {
    char *real = mira_realpath_dup(path);
    g_free(app->active_path);
    app->active_path = real ? real : g_strdup(path);
    char *theme = NULL, *variant = NULL;
    app_theme_for_active(app, &theme, &variant);
    MiraPalette np;
    if (mira_palette_for(theme ? theme : "", variant ? variant : "", &np) == 0) {
        mira_palette_free(&app->palette);
        app->palette = np;
    }
    free(theme);
    free(variant);
    mira_live_colors_for_scheme(&app->palette, app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO,
                                &app->live_colors);
    mira_render_prepare(&app->live_colors);
    app_apply_css(app);
    update_header_theme(app);
    if (app->active_preview && app->active_path) request_thumb(app, app->active_preview, app->active_path);
}

static gboolean work_finished_idle(gpointer data) {
    WorkResult *res = data;
    MiraApp *app = res->app;
    app->applying = 0;
    if (res->mode == WORK_APPLY) {
        if (res->rc == 0) {
            adopt_wallpaper(app, res->path);
            set_status(app, res->msg && res->msg[0] ? res->msg : "Wallpaper applied.");
        } else {
            char *err = g_strdup_printf("Could not apply wallpaper: %s",
                                        (res->msg && res->msg[0]) ? res->msg : "unknown error");
            set_status(app, err);
            g_free(err);
        }
    } else if (res->mode == WORK_LIVE) {
        if (res->rc == 0) {
            app->live_running = 1;
            g_free(app->live_scene);
            app->live_scene = g_strdup(res->scene ? res->scene : "");
            set_status(app, res->msg && res->msg[0] ? res->msg : "Live wallpaper applied.");
        } else {
            app->live_running = mira_live_running() ? 1 : 0;
            char *err = g_strdup_printf("Live wallpaper failed: %s",
                                        (res->msg && res->msg[0]) ? res->msg : "unknown error");
            set_status(app, err);
            g_free(err);
        }
    } else {
        /* WORK_STOP_LIVE: a static wallpaper is re-applied (which stops live) when one is known. */
        app->live_running = 0;
        g_free(app->live_scene);
        app->live_scene = NULL;
        if (res->rc == 0) {
            if (res->path && res->path[0]) adopt_wallpaper(app, res->path);
            set_status(app, res->msg && res->msg[0] ? res->msg : "Live wallpaper stopped.");
        } else {
            char *err = g_strdup_printf("Could not stop live wallpaper: %s",
                                        (res->msg && res->msg[0]) ? res->msg : "unknown error");
            set_status(app, err);
            g_free(err);
        }
    }
    refresh_active_markers(app);
    refresh_live_markers(app);
    refresh_now_panel(app);
    app_write_status(app);
    g_free(res->path);
    g_free(res->scene);
    g_free(res->msg);
    g_free(res);
    return G_SOURCE_REMOVE;
}

static gpointer work_thread(gpointer data) {
    WorkJob *job = data;
    WorkResult *res = g_new0(WorkResult, 1);
    res->app = job->app;
    res->mode = job->mode;
    res->path = job->path;   /* transfer */
    res->scene = job->scene; /* transfer */
    res->rc = 0;
    if (job->mode == WORK_APPLY) {
        res->rc = mira_apply_wallpaper(res->path, &res->msg);
    } else if (job->mode == WORK_LIVE) {
        mira_live_stop();
        mira_stop_swaybg();
        if (spawn_live_detached(res->scene, job->scheme) != 0) {
            res->rc = -1;
            res->msg = g_strdup("could not start the live wallpaper process.");
        } else {
            int up = 0;
            for (int i = 0; i < 80; i++) {
                if (mira_live_running()) { up = 1; break; }
                struct timespec ts = { 0, 25 * 1000 * 1000 };
                nanosleep(&ts, NULL);
            }
            if (up) {
                res->rc = 0;
                res->msg = g_strdup("Live wallpaper applied.");
            } else {
                res->rc = -1;
                res->msg = g_strdup("it needs a wlr-layer-shell compositor on $WAYLAND_DISPLAY.");
            }
        }
    } else {
        if (res->path && res->path[0]) {
            res->rc = mira_apply_wallpaper(res->path, &res->msg);
        } else {
            mira_live_stop();
            res->rc = 0;
            res->msg = g_strdup("Live wallpaper stopped.");
        }
    }
    g_free(job);
    g_idle_add(work_finished_idle, res);
    return NULL;
}

static void start_work(MiraApp *app, int mode, const char *path, const char *scene, const char *busy_msg) {
    if (!app) return;
    if (app->applying) {
        set_status(app, "A wallpaper change is already running…");
        return;
    }
    app->applying = 1;
    set_status(app, busy_msg);
    app_write_status(app);
    WorkJob *job = g_new0(WorkJob, 1);
    job->app = app;
    job->mode = mode;
    job->scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
    job->path = path ? g_strdup(path) : NULL;
    job->scene = scene ? g_strdup(scene) : NULL;
    GThread *th = g_thread_new("mira-work", work_thread, job);
    if (th) g_thread_unref(th);
}

static void start_apply(MiraApp *app, const char *path) {
    if (!app || !path || !path[0]) return;
    char *msg = g_strdup_printf("Applying %s…", strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
    start_work(app, WORK_APPLY, path, NULL, msg);
    g_free(msg);
}

static void start_live(MiraApp *app, int scene) {
    const MiraSceneInfo *info = mira_live_scene_info(scene);
    if (!app || !info) return;
    if (app->live_running && app->live_scene && strcmp(app->live_scene, info->id) == 0) {
        set_status(app, "That live style is already running.");
        return;
    }
    if (app->applying) {
        set_status(app, "A wallpaper change is already running…");
        return;
    }
    char *msg = g_strdup_printf("Starting %s…", info->name);
    start_work(app, WORK_LIVE, NULL, info->id, msg);
    g_free(msg);
}

static void start_stop_live(MiraApp *app) {
    if (!app) return;
    if (app->applying) {
        set_status(app, "A wallpaper change is already running…");
        return;
    }
    if (!app->live_running) {
        set_status(app, "No live wallpaper is running.");
        return;
    }
    if (app->active_path && app->active_path[0]) {
        set_status(app, "Stopping live wallpaper and restoring your static wallpaper…");
        start_work(app, WORK_STOP_LIVE, app->active_path, NULL, "Stopping live wallpaper…");
    } else {
        start_work(app, WORK_STOP_LIVE, NULL, NULL, "Stopping live wallpaper…");
    }
}

static void refresh_scheme_buttons(MiraApp *app) {
    if (!app) return;
    GtkWidget *btns[2] = { app->scheme_auto_btn, app->scheme_mono_btn };
    for (int i = 0; i < 2; i++) {
        if (!btns[i]) continue;
        GtkStyleContext *ctx = gtk_widget_get_style_context(btns[i]);
        if ((i == 1) == (app->scheme != 0)) gtk_style_context_add_class(ctx, "active");
        else gtk_style_context_remove_class(ctx, "active");
    }
}

static void set_scheme(MiraApp *app, int scheme) {
    if (!app) return;
    scheme = scheme ? 1 : 0;
    int changed = app->scheme != scheme;
    app->scheme = scheme;
    app->cfg.live_scheme = scheme;
    (void)mira_config_set_live_scheme(scheme);
    refresh_scheme_buttons(app);
    if (!changed) return;

    mira_live_colors_for_scheme(&app->palette,
                                app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO,
                                &app->live_colors);
    mira_render_prepare(&app->live_colors);
    for (guint i = 0; i < app->live_cards->len; i++) {
        LiveCard *c = g_ptr_array_index(app->live_cards, i);
        if (!c) continue;
        c->st.scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
        if (c->have_grid) live_card_render(c);
    }
    if (app->active_have_grid) {
        app->active_st.scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
        app_live_preview_render(app);
    }
    if (app->live_running && app->live_scene && app->live_scene[0]) {
        if (app->applying) {
            set_status(app, "Colour scheme saved — it will apply after the current change.");
        } else {
            start_work(app, WORK_LIVE, NULL, app->live_scene,
                       scheme ? "Switching live wallpaper to black & white…"
                              : "Switching live wallpaper to theme colours…");
        }
    } else {
        set_status(app, scheme ? "Black & white previews enabled." : "Theme-colour previews enabled.");
    }
    app_write_status(app);
}

static void on_scheme_clicked(GtkButton *btn, gpointer data) {
    (void)data;
    MiraApp *app = g_object_get_data(G_OBJECT(btn), "mira-app");
    const char *value = g_object_get_data(G_OBJECT(btn), "mira-scheme");
    if (app && value) set_scheme(app, strcmp(value, "mono") == 0);
}

static GtkWidget *make_scheme_button(MiraApp *app, const char *label, const char *value) {
    GtkWidget *btn = gtk_button_new_with_label(label);
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "seg-btn");
    gtk_widget_set_focus_on_click(btn, FALSE);
    gtk_widget_set_tooltip_text(btn, strcmp(value, "mono") == 0
        ? "High-contrast black & white glyph scenes"
        : "Match the live scenes to the active Mango theme palette");
    g_object_set_data(G_OBJECT(btn), "mira-app", app);
    g_object_set_data_full(G_OBJECT(btn), "mira-scheme", g_strdup(value), g_free);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_scheme_clicked), NULL);
    return btn;
}

static void on_wall_clicked(GtkButton *btn, gpointer data) {
    (void)btn;
    WallCard *card = data;
    MiraApp *app = g_object_get_data(G_OBJECT(btn), "mira-app");
    if (app && card) start_apply(app, card->path);
}

static GtkWidget *make_wall_card(MiraApp *app, const MiraWallpaper *w) {
    WallCard *card = g_new0(WallCard, 1);
    card->path = g_strdup(w->path);

    GtkWidget *btn = gtk_button_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "wall-btn");
    gtk_widget_set_focus_on_click(btn, FALSE);
    gtk_widget_set_tooltip_text(btn, w->path);
    g_object_set_data(G_OBJECT(btn), "mira-app", app);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    GtkWidget *image = gtk_image_new();
    GdkPixbuf *ph = placeholder_pixbuf(240, 135, app->palette.surface_high);
    if (ph) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(image), ph);
        g_object_unref(ph);
    }
    gtk_widget_set_size_request(image, 240, 135);
    GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(frame), "preview-frame");
    gtk_widget_set_halign(frame, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(frame), image, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), frame, FALSE, FALSE, 0);

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    const char *short_name = w->name && w->name[0] ? w->name : w->path;
    char *base = g_path_get_basename(short_name);
    GtkWidget *name = gtk_label_new(base);
    g_free(base);
    gtk_label_set_xalign(GTK_LABEL(name), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_width_chars(GTK_LABEL(name), 1);
    gtk_label_set_max_width_chars(GTK_LABEL(name), 34);
    gtk_style_context_add_class(gtk_widget_get_style_context(name), "wall-name");
    gtk_box_pack_start(GTK_BOX(row), name, TRUE, TRUE, 0);

    GtkWidget *badge = gtk_label_new("ACTIVE");
    gtk_style_context_add_class(gtk_widget_get_style_context(badge), "badge");
    gtk_widget_set_visible(badge, FALSE);
    gtk_box_pack_end(GTK_BOX(row), badge, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);

    char *meta_txt = g_strdup_printf("%s%s%s",
                                     w->theme[0] ? w->theme : "library",
                                     (w->theme[0] || w->variant[0]) ? " / " : "",
                                     w->variant[0] ? w->variant : "");
    GtkWidget *meta = gtk_label_new(meta_txt);
    g_free(meta_txt);
    gtk_label_set_xalign(GTK_LABEL(meta), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(meta), "wall-meta");
    gtk_box_pack_start(GTK_BOX(box), meta, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(btn), box);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_wall_clicked), card);

    card->button = btn;
    card->image = image;
    card->badge = badge;
    g_ptr_array_add(app->cards, card);
    return btn;
}

static void apply_filters(MiraApp *app) {
    char *needle = casefold(app->search_text);
    for (guint i = 0; i < app->cards->len; i++) {
        WallCard *c = g_ptr_array_index(app->cards, i);
        const MiraWallpaper *w = mira_find_by_path(&app->walls, c->path);
        int show = 1;
        if (app->filter_theme && app->filter_theme[0]) {
            show = w && strcmp(w->theme, app->filter_theme) == 0;
        }
        if (show && needle && needle[0] && w) {
            char *key = g_strdup_printf("%s %s %s", w->name, w->theme, w->variant);
            char *keyf = casefold(key);
            show = contains_ci(keyf, needle);
            g_free(key);
            g_free(keyf);
        }
        gtk_widget_set_visible(c->button, show ? TRUE : FALSE);
    }
    g_free(needle);
}

static void on_search_changed(GtkEditable *ed, gpointer data) {
    MiraApp *app = data;
    g_free(app->search_text);
    app->search_text = g_strdup(gtk_entry_get_text(GTK_ENTRY(ed)));
    apply_filters(app);
}

/* ------------------------------------------------------------------ */
/* Live previews                                                       */
/* ------------------------------------------------------------------ */

static void live_card_render(LiveCard *c) {
    MiraApp *app = c->app;
    if (!c->have_grid || !c->px || !c->image) return;
    mira_live_draw(&c->st, &c->grid);
    mira_render_full(&c->grid, &app->live_colors, c->px, PREVIEW_W);
    /* The renderer emits 0xFFRRGGBB (Wayland XRGB8888 memory order); convert to RGBA bytes for GdkPixbuf. */
    if (!c->pbuf) c->pbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, PREVIEW_W, PREVIEW_H);
    if (c->pbuf) {
        guchar *dst = gdk_pixbuf_get_pixels(c->pbuf);
        int rstride = gdk_pixbuf_get_rowstride(c->pbuf);
        for (int y = 0; y < PREVIEW_H; y++) {
            const uint32_t *src = c->px + (size_t)y * PREVIEW_W;
            guchar *d = dst + (size_t)y * (size_t)rstride;
            for (int x = 0; x < PREVIEW_W; x++) {
                uint32_t p = src[x];
                uint32_t q = 0xFF000000u
                           | ((p & 0x000000FFu) << 16)
                           | (p & 0x0000FF00u)
                           | ((p & 0x00FF0000u) >> 16);
                memcpy(d + x * 4, &q, 4);
            }
        }
        gtk_image_set_from_pixbuf(GTK_IMAGE(c->image), c->pbuf);
        gtk_widget_queue_draw(c->image);
    }
}

static void app_live_preview_free(MiraApp *app) {
    if (!app) return;
    if (app->active_have_grid) mira_grid_free(&app->active_grid);
    if (app->active_pbuf) {
        g_object_unref(app->active_pbuf);
        app->active_pbuf = NULL;
    }
    g_free(app->active_px);
    app->active_px = NULL;
    app->active_have_grid = 0;
    app->active_scene = -1;
}

static void app_live_preview_render(MiraApp *app) {
    if (!app || !app->active_have_grid || !app->active_px || !app->active_preview) return;
    mira_live_draw(&app->active_st, &app->active_grid);
    mira_render_full(&app->active_grid, &app->live_colors, app->active_px, HERO_W);
    if (!app->active_pbuf) app->active_pbuf = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, HERO_W, HERO_H);
    if (!app->active_pbuf) return;
    guchar *dst = gdk_pixbuf_get_pixels(app->active_pbuf);
    int rstride = gdk_pixbuf_get_rowstride(app->active_pbuf);
    for (int y = 0; y < HERO_H; y++) {
        const uint32_t *src = app->active_px + (size_t)y * HERO_W;
        guchar *d = dst + (size_t)y * (size_t)rstride;
        for (int x = 0; x < HERO_W; x++) {
            uint32_t p = src[x];
            uint32_t q = 0xFF000000u
                       | ((p & 0x000000FFu) << 16)
                       | (p & 0x0000FF00u)
                       | ((p & 0x00FF0000u) >> 16);
            memcpy(d + x * 4, &q, 4);
        }
    }
    gtk_image_set_from_pixbuf(GTK_IMAGE(app->active_preview), app->active_pbuf);
    gtk_widget_queue_draw(app->active_preview);
}

static void app_live_preview_ensure(MiraApp *app) {
    if (!app) return;
    int idx = (app->live_running && app->live_scene && app->live_scene[0])
            ? mira_live_scene_index(app->live_scene) : -1;
    if (idx < 0) {
        app_live_preview_free(app);
        return;
    }
    if (app->active_scene != idx || !app->active_have_grid) {
        app_live_preview_free(app);
        if (mira_grid_init(&app->active_grid, HERO_COLS, HERO_ROWS) == 0) {
            app->active_px = malloc((size_t)HERO_W * HERO_H * sizeof(uint32_t));
            if (app->active_px) {
                app->active_have_grid = 1;
                app->active_scene = idx;
            } else {
                mira_grid_free(&app->active_grid);
            }
        }
        if (app->active_have_grid) {
            mira_live_init(&app->active_st, idx, (uint32_t)(7 + idx));
            app->active_st.scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
            for (int i = 0; i < 26; i++) mira_live_step(&app->active_st, 1.0 / 24.0);
        }
    } else {
        app->active_st.scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
    }
    if (app->active_have_grid) app_live_preview_render(app);
}

static gboolean preview_timer_cb(gpointer data) {
    MiraApp *app = data;
    if (!app || !app->window) return G_SOURCE_REMOVE;
    if (!app->view || strcmp(app->view, "home") != 0) return G_SOURCE_CONTINUE;
    if (!gtk_widget_get_mapped(app->window)) return G_SOURCE_CONTINUE;
    gint64 now = g_get_monotonic_time();
    double dt = (double)(now - app->last_tick_us) / 1e6;
    if (dt < 0.0) dt = 0.0;
    if (dt > 0.25) dt = 0.25;
    app->last_tick_us = now;
    for (guint i = 0; i < app->live_cards->len; i++) {
        LiveCard *c = g_ptr_array_index(app->live_cards, i);
        if (!c->have_grid) continue;
        mira_live_step(&c->st, dt);
        live_card_render(c);
    }
    if (app->live_running && app->active_have_grid) {
        mira_live_step(&app->active_st, dt);
        app_live_preview_render(app);
    }
    return G_SOURCE_CONTINUE;
}

static void on_live_card_clicked(GtkButton *btn, gpointer data) {
    LiveCard *card = data;
    MiraApp *app = g_object_get_data(G_OBJECT(btn), "mira-app");
    if (app && card) start_live(app, card->scene);
}

static GtkWidget *make_live_card(MiraApp *app, int scene) {
    const MiraSceneInfo *info = mira_live_scene_info(scene);
    if (!info) return gtk_label_new("");
    LiveCard *card = g_new0(LiveCard, 1);
    card->app = app;
    card->scene = scene;
    card->last_tick = 0.0;
    if (mira_grid_init(&card->grid, PREVIEW_COLS, PREVIEW_ROWS) == 0) {
        card->px = malloc((size_t)PREVIEW_W * (size_t)PREVIEW_H * sizeof(uint32_t));
        if (card->px) card->have_grid = 1;
        else mira_grid_free(&card->grid);
    }
    mira_live_init(&card->st, scene, (uint32_t)(7 + scene));
    card->st.scheme = app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
    for (int i = 0; i < 26; i++) mira_live_step(&card->st, 1.0 / 24.0);

    GtkWidget *btn = gtk_button_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "live-card");
    gtk_widget_set_focus_on_click(btn, FALSE);
    g_object_set_data(G_OBJECT(btn), "mira-app", app);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_live_card_clicked), card);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 9);
    GtkWidget *image = gtk_image_new();
    GdkPixbuf *ph = placeholder_pixbuf(PREVIEW_W, PREVIEW_H, "#000000");
    if (ph) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(image), ph);
        g_object_unref(ph);
    }
    gtk_widget_set_size_request(image, PREVIEW_W, PREVIEW_H);
    GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(frame), "preview-frame");
    gtk_widget_set_halign(frame, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(frame), image, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), frame, FALSE, FALSE, 0);

    GtkWidget *trow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *title = gtk_label_new(info->name);
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(title), PANGO_ELLIPSIZE_END);
    gtk_style_context_add_class(gtk_widget_get_style_context(title), "live-title");
    gtk_box_pack_start(GTK_BOX(trow), title, TRUE, TRUE, 0);
    GtkWidget *badge = gtk_label_new("ACTIVE");
    gtk_style_context_add_class(gtk_widget_get_style_context(badge), "badge");
    gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
    gtk_widget_set_visible(badge, FALSE);
    gtk_box_pack_end(GTK_BOX(trow), badge, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), trow, FALSE, FALSE, 0);

    GtkWidget *desc = gtk_label_new(info->description);
    gtk_label_set_xalign(GTK_LABEL(desc), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(desc), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(desc), 48);
    gtk_style_context_add_class(gtk_widget_get_style_context(desc), "live-desc");
    gtk_widget_set_size_request(desc, -1, 34);
    gtk_box_pack_start(GTK_BOX(box), desc, FALSE, FALSE, 0);

    GtkWidget *cta = gtk_label_new("Apply live  →");
    gtk_label_set_xalign(GTK_LABEL(cta), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(cta), "live-cta");
    gtk_box_pack_start(GTK_BOX(box), cta, FALSE, FALSE, 0);

    gtk_container_add(GTK_CONTAINER(btn), box);
    card->button = btn;
    card->image = image;
    card->badge = badge;
    card->cta = cta;
    g_ptr_array_add(app->live_cards, card);
    return btn;
}

/* ------------------------------------------------------------------ */
/* Quick actions                                                       */
/* ------------------------------------------------------------------ */

static void on_quick_clicked(GtkButton *btn, gpointer data) {
    MiraApp *app = data;
    const char *action = g_object_get_data(G_OBJECT(btn), "mira-action");
    if (!app || !action) return;
    if (strcmp(action, "reapply") == 0) {
        if (!app->active_path) set_status(app, "No static wallpaper recorded to re-apply.");
        else start_apply(app, app->active_path);
    } else if (strcmp(action, "stoplive") == 0) {
        start_stop_live(app);
    } else if (strcmp(action, "folder") == 0) {
        char *uri = g_filename_to_uri(app->cfg.wallpaper_dir, NULL, NULL);
        if (uri) {
            GError *err = NULL;
            if (!g_app_info_launch_default_for_uri(uri, NULL, &err)) {
                if (err) g_clear_error(&err);
                set_status(app, "No file manager available for the wallpaper folder.");
            } else {
                set_status(app, "Opened the wallpaper folder.");
            }
            g_free(uri);
        } else {
            set_status(app, "Wallpaper folder is not available.");
        }
    } else if (strcmp(action, "reload") == 0) {
        int rc = mira_reload_mango();
        set_status(app, rc == 0 ? "Mango config reloaded." : "Could not reach Mango (mmsg).");
    } else if (strcmp(action, "gallery") == 0) {
        mira_ui_show_view(app, "wallpapers");
    }
}

static GtkWidget *make_quick_button(MiraApp *app, const char *icon_name, const char *label, const char *action) {
    GtkWidget *btn = gtk_button_new();
    gtk_style_context_add_class(gtk_widget_get_style_context(btn), "action-btn");
    gtk_widget_set_focus_on_click(btn, FALSE);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 7);
    GtkWidget *img = gtk_image_new_from_icon_name(icon_name, GTK_ICON_SIZE_BUTTON);
    GtkWidget *lbl = gtk_label_new(label);
    gtk_box_pack_start(GTK_BOX(box), img, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(btn), box);
    g_object_set_data_full(G_OBJECT(btn), "mira-action", g_strdup(action), g_free);
    g_signal_connect(btn, "clicked", G_CALLBACK(on_quick_clicked), app);
    return btn;
}

/* ------------------------------------------------------------------ */
/* Views                                                               */
/* ------------------------------------------------------------------ */

static void mira_ui_show_view(MiraApp *app, const char *view) {
    if (!app || !view) return;
    g_free(app->view);
    app->view = g_strdup(view);
    gtk_stack_set_visible_child_name(GTK_STACK(app->stack), view);
    if (strcmp(view, "wallpapers") == 0 && !app->wall_thumbs_started) {
        app->wall_thumbs_started = 1;
        for (guint i = 0; i < app->cards->len; i++) {
            WallCard *c = g_ptr_array_index(app->cards, i);
            request_thumb(app, c->image, c->path);
        }
    }
    GtkStyleContext *hc = gtk_widget_get_style_context(app->live_btn);
    GtkStyleContext *wc = gtk_widget_get_style_context(app->wall_btn);
    if (strcmp(view, "wallpapers") == 0) {
        gtk_style_context_remove_class(hc, "active");
        gtk_style_context_add_class(wc, "active");
    } else {
        gtk_style_context_add_class(hc, "active");
        gtk_style_context_remove_class(wc, "active");
        app->last_tick_us = g_get_monotonic_time();
    }
    app_write_status(app);
}

static void on_nav_clicked(GtkButton *btn, gpointer data) {
    (void)data;
    MiraApp *app = g_object_get_data(G_OBJECT(btn), "mira-app");
    const char *view = g_object_get_data(G_OBJECT(btn), "mira-view");
    if (app && view) mira_ui_show_view(app, view);
}

static void on_pill_clicked(GtkButton *btn, gpointer data) {
    FilterPill *pill = data;
    MiraApp *app = g_object_get_data(G_OBJECT(btn), "mira-app");
    if (!app) return;
    g_free(app->filter_theme);
    app->filter_theme = (pill && pill->theme && pill->theme[0]) ? g_strdup(pill->theme) : NULL;
    for (guint i = 0; i < app->pills->len; i++) {
        FilterPill *p = g_ptr_array_index(app->pills, i);
        GtkStyleContext *ctx = gtk_widget_get_style_context(p->button);
        int active = 0;
        if (!app->filter_theme) active = (p->theme && p->theme[0] == '\0');
        else if (p->theme) active = (strcmp(p->theme, app->filter_theme) == 0);
        if (active) gtk_style_context_add_class(ctx, "active");
        else gtk_style_context_remove_class(ctx, "active");
    }
    apply_filters(app);
}

static GtkWidget *build_home_view(MiraApp *app) {
    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_set_margin_start(root, 28);
    gtk_widget_set_margin_end(root, 28);
    gtk_widget_set_margin_top(root, 12);
    gtk_widget_set_margin_bottom(root, 28);
    gtk_container_add(GTK_CONTAINER(scroll), root);

    GtkWidget *eyebrow = gtk_label_new("ANIMATED GLYPH WALLPAPERS");
    gtk_label_set_xalign(GTK_LABEL(eyebrow), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(eyebrow), "eyebrow");
    gtk_box_pack_start(GTK_BOX(root), eyebrow, FALSE, FALSE, 0);

    GtkWidget *title = gtk_label_new("Live wallpapers");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(title), "page-title");
    gtk_box_pack_start(GTK_BOX(root), title, FALSE, FALSE, 0);

    GtkWidget *sub = gtk_label_new("Choose an animation style for your desktop background. Every scene is drawn live as glyph art — no video files and almost no CPU.");
    gtk_label_set_xalign(GTK_LABEL(sub), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(sub), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(sub), 84);
    gtk_style_context_add_class(gtk_widget_get_style_context(sub), "subtitle");
    gtk_box_pack_start(GTK_BOX(root), sub, FALSE, FALSE, 0);

    /* Now showing / live panel */
    GtkWidget *panel = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 18);
    gtk_style_context_add_class(gtk_widget_get_style_context(panel), "panel");
    GtkWidget *preview = gtk_image_new();
    GdkPixbuf *pb = placeholder_pixbuf(240, 135, "#000000");
    if (pb) {
        gtk_image_set_from_pixbuf(GTK_IMAGE(preview), pb);
        g_object_unref(pb);
    }
    gtk_widget_set_size_request(preview, 240, 135);
    app->active_preview = preview;
    GtkWidget *frame = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(frame), "preview-frame");
    gtk_widget_set_valign(frame, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(frame, GTK_ALIGN_START);
    gtk_box_pack_start(GTK_BOX(frame), preview, FALSE, FALSE, 0);
    app->active_frame = frame;
    gtk_box_pack_start(GTK_BOX(panel), frame, FALSE, FALSE, 0);

    GtkWidget *pbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_set_valign(pbox, GTK_ALIGN_CENTER);
    GtkWidget *chip = gtk_label_new("NOW SHOWING");
    gtk_style_context_add_class(gtk_widget_get_style_context(chip), "chip");
    gtk_widget_set_halign(chip, GTK_ALIGN_START);
    app->active_chip = chip;
    gtk_box_pack_start(GTK_BOX(pbox), chip, FALSE, FALSE, 0);

    GtkWidget *aname = gtk_label_new("No wallpaper selected");
    gtk_label_set_xalign(GTK_LABEL(aname), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(aname), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(aname), 40);
    gtk_style_context_add_class(gtk_widget_get_style_context(aname), "hero-title");
    app->active_name = aname;
    gtk_box_pack_start(GTK_BOX(pbox), aname, FALSE, FALSE, 0);

    GtkWidget *ameta = gtk_label_new("Pick a live style or choose a static image from the gallery.");
    gtk_label_set_xalign(GTK_LABEL(ameta), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(ameta), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(ameta), 56);
    gtk_style_context_add_class(gtk_widget_get_style_context(ameta), "subtitle");
    app->active_meta = ameta;
    gtk_box_pack_start(GTK_BOX(pbox), ameta, FALSE, FALSE, 0);

    GtkWidget *brow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    GtkWidget *open_gal = gtk_button_new_with_label("Open gallery  →");
    gtk_style_context_add_class(gtk_widget_get_style_context(open_gal), "primary-btn");
    gtk_widget_set_focus_on_click(open_gal, FALSE);
    g_object_set_data(G_OBJECT(open_gal), "mira-app", app);
    g_object_set_data_full(G_OBJECT(open_gal), "mira-view", g_strdup("wallpapers"), g_free);
    g_signal_connect(open_gal, "clicked", G_CALLBACK(on_nav_clicked), NULL);
    GtkWidget *stop_btn = make_quick_button(app, "media-playback-stop-symbolic", "Stop live", "stoplive");
    app->stop_live_btn = stop_btn;
    gtk_box_pack_start(GTK_BOX(brow), open_gal, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brow), stop_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(pbox), brow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(panel), pbox, TRUE, TRUE, 0);
    gtk_box_pack_start(GTK_BOX(root), panel, FALSE, FALSE, 0);

    /* Animation style cards + colour scheme toggle */
    GtkWidget *style_head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *styles_title = gtk_label_new("ANIMATION STYLES");
    gtk_label_set_xalign(GTK_LABEL(styles_title), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(styles_title), "section-title");
    gtk_box_pack_start(GTK_BOX(style_head), styles_title, FALSE, FALSE, 0);
    int nscenes = mira_live_scene_count();
    char *scene_count = g_strdup_printf("%d scenes", nscenes);
    GtkWidget *count_chip = gtk_label_new(scene_count);
    g_free(scene_count);
    gtk_style_context_add_class(gtk_widget_get_style_context(count_chip), "chip-soft");
    gtk_widget_set_valign(count_chip, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(style_head), count_chip, FALSE, FALSE, 0);
    GtkWidget *scheme_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
    gtk_style_context_add_class(gtk_widget_get_style_context(scheme_box), "segmented");
    gtk_widget_set_valign(scheme_box, GTK_ALIGN_CENTER);
    app->scheme_auto_btn = make_scheme_button(app, "Theme colours", "auto");
    app->scheme_mono_btn = make_scheme_button(app, "Black & white", "mono");
    gtk_box_pack_start(GTK_BOX(scheme_box), app->scheme_auto_btn, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(scheme_box), app->scheme_mono_btn, FALSE, FALSE, 0);
    gtk_box_pack_end(GTK_BOX(style_head), scheme_box, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), style_head, FALSE, FALSE, 0);

    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 16);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);
    for (int i = 0; i < nscenes; i++) {
        GtkWidget *card = make_live_card(app, i);
        gtk_grid_attach(GTK_GRID(grid), card, i % 2, i / 2, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(root), grid, FALSE, FALSE, 0);

    /* Quick actions */
    GtkWidget *qtitle = gtk_label_new("QUICK ACTIONS");
    gtk_label_set_xalign(GTK_LABEL(qtitle), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(qtitle), "section-title");
    gtk_box_pack_start(GTK_BOX(root), qtitle, FALSE, FALSE, 0);
    GtkWidget *qpanel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(qpanel), "quick-panel");
    GtkWidget *qflow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
    gtk_box_pack_start(GTK_BOX(qflow), make_quick_button(app, "view-refresh-symbolic", "Re-apply theme", "reapply"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qflow), make_quick_button(app, "folder-pictures-symbolic", "Wallpapers folder", "folder"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qflow), make_quick_button(app, "preferences-desktop-theme-symbolic", "Reload Mango", "reload"), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(qpanel), qflow, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), qpanel, FALSE, FALSE, 0);

    GtkWidget *hint = gtk_label_new("Live scenes run in a tiny background process (atlas-bg --live). Applying a static wallpaper stops the live scene automatically.");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_label_set_line_wrap(GTK_LABEL(hint), TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(hint), 84);
    gtk_style_context_add_class(gtk_widget_get_style_context(hint), "hint");
    gtk_box_pack_start(GTK_BOX(root), hint, FALSE, FALSE, 0);

    return scroll;
}

static GtkWidget *build_wall_view(MiraApp *app) {
    GtkWidget *outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 11);
    gtk_widget_set_margin_start(outer, 28);
    gtk_widget_set_margin_end(outer, 28);
    gtk_widget_set_margin_top(outer, 12);

    GtkWidget *eyebrow = gtk_label_new("STATIC COLLECTION");
    gtk_label_set_xalign(GTK_LABEL(eyebrow), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(eyebrow), "eyebrow");
    gtk_box_pack_start(GTK_BOX(outer), eyebrow, FALSE, FALSE, 0);

    GtkWidget *headrow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *title = gtk_label_new("Wallpapers");
    gtk_label_set_xalign(GTK_LABEL(title), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(title), "page-title");
    gtk_box_pack_start(GTK_BOX(headrow), title, FALSE, FALSE, 0);
    char *count_txt = g_strdup_printf("%zu in library", app->walls.count);
    GtkWidget *count = gtk_label_new(count_txt);
    g_free(count_txt);
    gtk_style_context_add_class(gtk_widget_get_style_context(count), "chip-soft");
    gtk_widget_set_valign(count, GTK_ALIGN_CENTER);
    gtk_box_pack_start(GTK_BOX(headrow), count, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(outer), headrow, FALSE, FALSE, 0);

    GtkWidget *fbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    app->filter_bar = fbar;
    gtk_box_pack_start(GTK_BOX(outer), fbar, FALSE, FALSE, 0);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_widget_set_margin_bottom(scroll, 14);

    GtkWidget *flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 2);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 3);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 16);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 16);
    gtk_widget_set_valign(flow, GTK_ALIGN_START);
    gtk_widget_set_margin_top(flow, 6);
    gtk_widget_set_margin_bottom(flow, 10);
    app->wall_flow = flow;

    if (app->walls.count == 0) {
        char *empty = g_strdup_printf("No images found in %s — add a config at ~/.config/atlas-bg/config.conf to point elsewhere.",
                                      safe(app->cfg.wallpaper_dir));
        GtkWidget *lbl = gtk_label_new(empty);
        g_free(empty);
        gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
        gtk_label_set_max_width_chars(GTK_LABEL(lbl), 60);
        gtk_label_set_justify(GTK_LABEL(lbl), GTK_JUSTIFY_CENTER);
        gtk_style_context_add_class(gtk_widget_get_style_context(lbl), "muted");
        gtk_widget_set_halign(lbl, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(lbl, GTK_ALIGN_CENTER);
        gtk_widget_set_vexpand(lbl, TRUE);
        gtk_container_add(GTK_CONTAINER(scroll), lbl);
    } else {
        gtk_container_add(GTK_CONTAINER(scroll), flow);
    }
    gtk_box_pack_start(GTK_BOX(outer), scroll, TRUE, TRUE, 0);
    return outer;
}

static void build_pills(MiraApp *app) {
    GtkWidget *bar = app->filter_bar;
    if (!bar) return;
    GList *children = gtk_container_get_children(GTK_CONTAINER(bar));
    for (GList *l = children; l; l = l->next) gtk_widget_destroy(GTK_WIDGET(l->data));
    g_list_free(children);
    g_ptr_array_set_size(app->pills, 0);

    GPtrArray *themes = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(themes, g_strdup(""));
    for (size_t i = 0; i < app->walls.count; i++) {
        const char *t = app->walls.items[i].theme;
        if (!t || !t[0]) continue;
        int exists = 0;
        for (guint k = 0; k < themes->len; k++) {
            if (strcmp(g_ptr_array_index(themes, k), t) == 0) { exists = 1; break; }
        }
        if (!exists) g_ptr_array_add(themes, g_strdup(t));
    }
    for (guint i = 0; i < themes->len; i++) {
        const char *t = g_ptr_array_index(themes, i);
        const char *label = t[0] ? t : "All";
        GtkWidget *btn = gtk_button_new_with_label(label);
        gtk_style_context_add_class(gtk_widget_get_style_context(btn), "pill");
        gtk_widget_set_focus_on_click(btn, FALSE);
        g_object_set_data(G_OBJECT(btn), "mira-app", app);
        FilterPill *pill = g_new0(FilterPill, 1);
        pill->theme = g_strdup(t);
        pill->button = btn;
        g_signal_connect(btn, "clicked", G_CALLBACK(on_pill_clicked), pill);
        gtk_box_pack_start(GTK_BOX(bar), btn, FALSE, FALSE, 0);
        g_ptr_array_add(app->pills, pill);
        if ((!app->filter_theme && !t[0]) ||
            (app->filter_theme && strcmp(app->filter_theme, t) == 0)) {
            gtk_style_context_add_class(gtk_widget_get_style_context(btn), "active");
        }
    }
    g_ptr_array_free(themes, TRUE);
}

/* ------------------------------------------------------------------ */
/* Window assembly                                                     */
/* ------------------------------------------------------------------ */

static gboolean on_key_press(GtkWidget *w, GdkEventKey *ev, gpointer data) {
    (void)w;
    MiraApp *app = data;
    if (ev->keyval == GDK_KEY_Escape) {
        if (app->search && gtk_widget_has_focus(app->search)) {
            gtk_entry_set_text(GTK_ENTRY(app->search), "");
            return TRUE;
        }
        gtk_widget_destroy(app->window);
        return TRUE;
    }
    if ((ev->state & GDK_CONTROL_MASK) && ev->keyval == GDK_KEY_f) {
        if (app->view && strcmp(app->view, "wallpapers") != 0) mira_ui_show_view(app, "wallpapers");
        gtk_widget_grab_focus(app->search);
        return TRUE;
    }
    return FALSE;
}

static void on_destroy(GtkWidget *w, gpointer data) {
    (void)w;
    MiraApp *app = data;
    if (app->preview_timer) {
        g_source_remove(app->preview_timer);
        app->preview_timer = 0;
    }
    if (app->thumb_pool) {
        g_thread_pool_free(app->thumb_pool, TRUE, TRUE);
        app->thumb_pool = NULL;
    }
    if (app->live_running) {
        /* Keep the constellation status describing the running live scene. */
        app_write_status(app);
    } else {
        mira_status_remove();
    }
    gtk_main_quit();
}

static GtkWidget *build_sidebar(MiraApp *app) {
    GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_style_context_add_class(gtk_widget_get_style_context(side), "sidebar");
    gtk_widget_set_size_request(side, 208, -1);

    GtkWidget *brandbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gtk_widget_set_margin_start(brandbox, 16);
    gtk_widget_set_margin_end(brandbox, 16);
    gtk_widget_set_margin_top(brandbox, 22);
    gtk_widget_set_margin_bottom(brandbox, 18);
    GtkWidget *mark = gtk_label_new("M");
    gtk_style_context_add_class(gtk_widget_get_style_context(mark), "brand-mark");
    gtk_widget_set_valign(mark, GTK_ALIGN_CENTER);
    GtkWidget *btext = gtk_box_new(GTK_ORIENTATION_VERTICAL, 1);
    gtk_widget_set_valign(btext, GTK_ALIGN_CENTER);
    GtkWidget *brand = gtk_label_new("Mira");
    gtk_label_set_xalign(GTK_LABEL(brand), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(brand), "brand");
    GtkWidget *bsub = gtk_label_new("ATLAS BACKGROUND");
    gtk_label_set_xalign(GTK_LABEL(bsub), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(bsub), "brand-sub");
    gtk_box_pack_start(GTK_BOX(btext), brand, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(btext), bsub, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brandbox), mark, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(brandbox), btext, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), brandbox, FALSE, FALSE, 0);

    GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(nav, 12);
    gtk_widget_set_margin_end(nav, 12);
    struct { const char *icon; const char *label; const char *view; int is_live; } items[] = {
        { "media-playback-start-symbolic", "Live wallpapers", "home", 1 },
        { "preferences-desktop-wallpaper-symbolic", "Wallpapers", "wallpapers", 0 },
    };
    for (int i = 0; i < 2; i++) {
        GtkWidget *btn = gtk_button_new();
        gtk_style_context_add_class(gtk_widget_get_style_context(btn), "nav-btn");
        gtk_widget_set_focus_on_click(btn, FALSE);
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 9);
        GtkWidget *img = gtk_image_new_from_icon_name(items[i].icon, GTK_ICON_SIZE_BUTTON);
        GtkWidget *lbl = gtk_label_new(items[i].label);
        gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
        gtk_box_pack_start(GTK_BOX(row), img, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(row), lbl, FALSE, FALSE, 0);
        gtk_container_add(GTK_CONTAINER(btn), row);
        g_object_set_data(G_OBJECT(btn), "mira-app", app);
        g_object_set_data_full(G_OBJECT(btn), "mira-view", g_strdup(items[i].view), g_free);
        g_signal_connect(btn, "clicked", G_CALLBACK(on_nav_clicked), NULL);
        gtk_box_pack_start(GTK_BOX(nav), btn, FALSE, FALSE, 0);
        if (items[i].is_live) app->live_btn = btn;
        else app->wall_btn = btn;
    }
    gtk_box_pack_start(GTK_BOX(side), nav, FALSE, FALSE, 0);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_vexpand(spacer, TRUE);
    gtk_box_pack_start(GTK_BOX(side), spacer, TRUE, TRUE, 0);

    GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_margin_start(foot, 18);
    gtk_widget_set_margin_end(foot, 18);
    gtk_widget_set_margin_bottom(foot, 18);
    GtkWidget *ver = gtk_label_new("v" MIRA_VERSION " · constellation node");
    gtk_label_set_xalign(GTK_LABEL(ver), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(ver), "side-meta");
    GtkWidget *hint = gtk_label_new("Ctrl+F search · Esc close");
    gtk_label_set_xalign(GTK_LABEL(hint), 0.0f);
    gtk_style_context_add_class(gtk_widget_get_style_context(hint), "side-meta");
    gtk_box_pack_start(GTK_BOX(foot), ver, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(foot), hint, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(side), foot, FALSE, FALSE, 0);
    return side;
}

static GtkWidget *build_header(MiraApp *app) {
    GtkWidget *header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_style_context_add_class(gtk_widget_get_style_context(header), "topbar");
    gtk_widget_set_margin_start(header, 28);
    gtk_widget_set_margin_end(header, 22);
    gtk_widget_set_margin_top(header, 18);
    gtk_widget_set_margin_bottom(header, 8);

    GtkWidget *theme = gtk_label_new("theme");
    gtk_label_set_ellipsize(GTK_LABEL(theme), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(theme), 24);
    gtk_style_context_add_class(gtk_widget_get_style_context(theme), "chip");
    app->header_theme = theme;
    gtk_box_pack_start(GTK_BOX(header), theme, FALSE, FALSE, 0);

    GtkWidget *search = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), "Search wallpapers, themes…");
    gtk_entry_set_icon_from_icon_name(GTK_ENTRY(search), GTK_ENTRY_ICON_PRIMARY, "system-search-symbolic");
    gtk_style_context_add_class(gtk_widget_get_style_context(search), "search");
    gtk_widget_set_hexpand(search, TRUE);
    app->search = search;
    g_signal_connect(search, "changed", G_CALLBACK(on_search_changed), app);
    gtk_box_pack_start(GTK_BOX(header), search, TRUE, TRUE, 0);

    GtkWidget *close = gtk_button_new_with_label("✕");
    gtk_style_context_add_class(gtk_widget_get_style_context(close), "close-btn");
    gtk_widget_set_focus_on_click(close, FALSE);
    gtk_widget_set_tooltip_text(close, "Close (Esc)");
    g_signal_connect_swapped(close, "clicked", G_CALLBACK(gtk_widget_destroy), app->window);
    gtk_box_pack_end(GTK_BOX(header), close, FALSE, FALSE, 0);
    return header;
}

int mira_ui_run(const MiraConfig *cfg) {
    g_set_prgname("atlas-bg");
    g_set_application_name("Mira");
    if (!gtk_init_check(NULL, NULL)) {
        fprintf(stderr, "atlas-bg: could not open display\n");
        return 1;
    }

    MiraApp *app = g_new0(MiraApp, 1);
    if (cfg) app->cfg = *cfg;
    else mira_config_default(&app->cfg);
    if (cfg) app->cfg.wallpaper_dir = g_strdup(cfg->wallpaper_dir);
    app->cards = g_ptr_array_new_with_free_func(free_wall_card);
    app->pills = g_ptr_array_new_with_free_func(free_pill);
    app->live_cards = g_ptr_array_new_with_free_func(free_live_card);
    app->view = g_strdup("home");
    app->search_text = g_strdup("");
    app->last_action = g_strdup("open");
    app->palette = (MiraPalette){0};
    mira_palette_default(&app->palette);
    app->scheme = app->cfg.live_scheme ? 1 : 0;
    app->active_scene = -1;

    app->active_path = mira_active_wallpaper();
    mira_scan_wallpapers(app->cfg.wallpaper_dir ? app->cfg.wallpaper_dir : "", &app->walls);

    /* Match the UI palette to the active wallpaper's named palette. */
    if (app->active_path) {
        char *theme = NULL, *variant = NULL;
        app_theme_for_active(app, &theme, &variant);
        MiraPalette np;
        if (mira_palette_for(theme ? theme : "", variant ? variant : "", &np) == 0) {
            mira_palette_free(&app->palette);
            app->palette = np;
        }
        free(theme);
        free(variant);
    }
    mira_live_colors_for_scheme(&app->palette, app->scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO,
                                &app->live_colors);
    mira_render_prepare(&app->live_colors);
    app_reload_live_state(app);

    app->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app->window), "Mira — ATLAS Background");
    gtk_window_set_default_size(GTK_WINDOW(app->window), app->cfg.window_width, app->cfg.window_height);
    gtk_window_set_decorated(GTK_WINDOW(app->window), FALSE);
    gtk_window_set_icon_name(GTK_WINDOW(app->window), "atlas-bg");
    gtk_widget_set_size_request(app->window, 760, 460);
    g_signal_connect(app->window, "key-press-event", G_CALLBACK(on_key_press), app);
    g_signal_connect(app->window, "destroy", G_CALLBACK(on_destroy), app);

    GtkWidget *root = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_style_context_add_class(gtk_widget_get_style_context(root), "mira-root");
    GtkWidget *sidebar = build_sidebar(app);
    gtk_box_pack_start(GTK_BOX(root), sidebar, FALSE, FALSE, 0);

    GtkWidget *mainbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_box_pack_start(GTK_BOX(mainbox), build_header(app), FALSE, FALSE, 0);

    app->stack = gtk_stack_new();
    gtk_stack_set_transition_type(GTK_STACK(app->stack), GTK_STACK_TRANSITION_TYPE_NONE);
    gtk_stack_add_named(GTK_STACK(app->stack), build_home_view(app), "home");
    gtk_stack_add_named(GTK_STACK(app->stack), build_wall_view(app), "wallpapers");
    gtk_box_pack_start(GTK_BOX(mainbox), app->stack, TRUE, TRUE, 0);

    GtkWidget *status = gtk_label_new("Ready");
    gtk_label_set_xalign(GTK_LABEL(status), 0.0f);
    gtk_label_set_ellipsize(GTK_LABEL(status), PANGO_ELLIPSIZE_END);
    gtk_style_context_add_class(gtk_widget_get_style_context(status), "status-bar");
    app->status_label = status;
    gtk_box_pack_start(GTK_BOX(mainbox), status, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(root), mainbox, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(app->window), root);

    app_apply_css(app);

    /* Populate gallery */
    if (app->walls.count > 0) {
        for (size_t i = 0; i < app->walls.count; i++) {
            GtkWidget *card = make_wall_card(app, &app->walls.items[i]);
            gtk_container_add(GTK_CONTAINER(app->wall_flow), card);
        }
        build_pills(app);
    }

    /* First live preview frame for each animation style, then animate. */
    for (guint i = 0; i < app->live_cards->len; i++) {
        LiveCard *c = g_ptr_array_index(app->live_cards, i);
        if (c->have_grid) live_card_render(c);
    }
    app->last_tick_us = g_get_monotonic_time();
    app->preview_timer = g_timeout_add(PREVIEW_INTERVAL_MS, preview_timer_cb, app);

    refresh_scheme_buttons(app);
    refresh_active_markers(app);
    refresh_live_markers(app);
    refresh_now_panel(app);
    update_header_theme(app);
    if (app->active_path && !app->live_running) request_thumb(app, app->active_preview, app->active_path);

    gtk_stack_set_visible_child_name(GTK_STACK(app->stack), "home");
    gtk_style_context_add_class(gtk_widget_get_style_context(app->live_btn), "active");

    gtk_widget_show_all(app->window);
    /* GTK only honours stack switches once the stack is realized, so apply the
       requested start view after show_all. */
    const char *start_view = g_getenv("MIRA_VIEW");
    if (start_view && strcmp(start_view, "wallpapers") == 0) {
        mira_ui_show_view(app, "wallpapers");
    } else {
        gtk_stack_set_visible_child_name(GTK_STACK(app->stack), "home");
    }
    /* show_all reveals every child, so re-apply hidden badges/status after it. */
    refresh_scheme_buttons(app);
    refresh_active_markers(app);
    refresh_live_markers(app);
    refresh_now_panel(app);
    if (app->view && strcmp(app->view, "wallpapers") == 0) gtk_widget_grab_focus(app->search);
    app_write_status(app);

    gtk_main();

    if (app->preview_timer) {
        g_source_remove(app->preview_timer);
        app->preview_timer = 0;
    }
    if (app->thumb_pool) {
        g_thread_pool_free(app->thumb_pool, TRUE, TRUE);
        app->thumb_pool = NULL;
    }
    if (app->css) g_object_unref(app->css);
    app_live_preview_free(app);
    g_ptr_array_free(app->live_cards, TRUE);
    g_ptr_array_free(app->cards, TRUE);
    g_ptr_array_free(app->pills, TRUE);
    mira_wallpaper_list_free(&app->walls);
    mira_palette_free(&app->palette);
    mira_config_free(&app->cfg);
    g_free(app->active_path);
    g_free(app->view);
    g_free(app->filter_theme);
    g_free(app->search_text);
    g_free(app->last_action);
    g_free(app->live_scene);
    g_free(app);
    return 0;
}
