#include "live/live.h"

#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <wayland-client.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MIRA_LIVE_MAX_BUFFER_BYTES ((size_t)64u * 1024u * 1024u)
#define MIRA_LIVE_DAMAGE_MAX 64

typedef struct App {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct zwlr_layer_shell_v1 *layer_shell;
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    struct wl_output *output;
    struct wl_output *entered_output;
    struct wl_callback *frame_cb;
    struct wl_buffer *buffers[2];
    uint32_t *pixels[2];
    size_t bytes[2];
    int buf_free[2];
    int buf_full[2];
    MiraCell *buf_prev[2];  /* last cell grid drawn into each buffer */
    int buf_snap[2];        /* 1 when buf_prev[i] is valid */
    unsigned buffer_serial;
    int last_index;
    int scale;
    int output_scale;
    int mode_w, mode_h;
    int width, height;
    int pixel_w, pixel_h;
    int cols, rows;
    int configured;
    int frame_ready;
    int closed;
    int running;
    int pid_written;
    int scene;
    int fps;
    int scheme;
    double last_frame;
    double last_tick;
    int have_tick;
    MiraGrid grid;
    MiraLiveState state;
    MiraLiveColors colors;
    char *wallpaper;
    char *theme;
    char *variant;
    size_t status_count;
    char *pid_path;
    int sig_pipe[2];
    int sig_installed;
} App;

/* ------------------------------------------------------------------ */
/* Signals (self-pipe)                                                 */
/* ------------------------------------------------------------------ */

static volatile sig_atomic_t g_stop = 0;
static int g_sig_write_fd = -1;
static int g_sig_installed = 0;
static struct sigaction g_old_int;
static struct sigaction g_old_term;
static struct sigaction g_old_hup;
static struct sigaction g_old_pipe;

static void sig_handler(int sig) {
    (void)sig;
    int saved = errno;
    g_stop = 1;
    if (g_sig_write_fd >= 0) {
        char b = 1;
        ssize_t r = write(g_sig_write_fd, &b, 1);
        (void)r;
    }
    errno = saved;
}

static int install_signals(int write_fd) {
    g_sig_write_fd = write_fd;
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = sig_handler;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    int installed = 0;
    if (sigaction(SIGINT, &sa, &g_old_int) == 0) installed |= 1;
    if (sigaction(SIGTERM, &sa, &g_old_term) == 0) installed |= 2;
    if (sigaction(SIGHUP, &sa, &g_old_hup) == 0) installed |= 4;
    struct sigaction ign;
    memset(&ign, 0, sizeof(ign));
    ign.sa_handler = SIG_IGN;
    sigemptyset(&ign.sa_mask);
    if (sigaction(SIGPIPE, &ign, &g_old_pipe) == 0) installed |= 8;
    g_sig_installed = installed;
    return installed ? 0 : -1;
}

static void restore_signals(void) {
    if (g_sig_installed & 1) sigaction(SIGINT, &g_old_int, NULL);
    if (g_sig_installed & 2) sigaction(SIGTERM, &g_old_term, NULL);
    if (g_sig_installed & 4) sigaction(SIGHUP, &g_old_hup, NULL);
    if (g_sig_installed & 8) sigaction(SIGPIPE, &g_old_pipe, NULL);
    g_sig_installed = 0;
    g_sig_write_fd = -1;
    g_stop = 0;
}

static int make_signal_pipe(int fds[2]) {
    if (pipe(fds) != 0) return -1;
    for (int i = 0; i < 2; i++) {
        int fl = fcntl(fds[i], F_GETFL);
        if (fl >= 0) (void)fcntl(fds[i], F_SETFL, fl | O_NONBLOCK);
        int fdfl = fcntl(fds[i], F_GETFD);
        if (fdfl >= 0) (void)fcntl(fds[i], F_SETFD, fdfl | FD_CLOEXEC);
    }
    return 0;
}

static void drain_signal_pipe(int fd) {
    if (fd < 0) return;
    char buf[64];
    while (read(fd, buf, sizeof(buf)) > 0) { }
}

/* ------------------------------------------------------------------ */
/* Time                                                                */
/* ------------------------------------------------------------------ */

static double now_seconds(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) return 0.0;
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

/* ------------------------------------------------------------------ */
/* Wayland listeners                                                   */
/* ------------------------------------------------------------------ */

static void output_geometry(void *data, struct wl_output *output,
                            int32_t x, int32_t y, int32_t pw, int32_t ph,
                            int32_t subpixel, const char *make, const char *model,
                            int32_t transform) {
    (void)data; (void)output; (void)x; (void)y; (void)pw; (void)ph;
    (void)subpixel; (void)make; (void)model; (void)transform;
}

static void output_mode(void *data, struct wl_output *output, uint32_t flags,
                        int32_t width, int32_t height, int32_t refresh) {
    (void)output; (void)refresh;
    App *app = (App *)data;
    if (!app) return;
    if ((flags & WL_OUTPUT_MODE_CURRENT) && width > 0 && height > 0) {
        app->mode_w = width;
        app->mode_h = height;
    }
}

static void output_done(void *data, struct wl_output *output) {
    (void)data; (void)output;
}

static void output_scale(void *data, struct wl_output *output, int32_t factor) {
    (void)output;
    App *app = (App *)data;
    if (!app) return;
    if (factor < 1) factor = 1;
    if (factor > 3) factor = 3;
    app->output_scale = factor;
}

static void output_name(void *data, struct wl_output *output, const char *name) {
    (void)data; (void)output; (void)name;
}

static void output_description(void *data, struct wl_output *output, const char *description) {
    (void)data; (void)output; (void)description;
}

static const struct wl_output_listener output_listener = {
    output_geometry, output_mode, output_done, output_scale, output_name, output_description
};

static void surface_enter(void *data, struct wl_surface *surface, struct wl_output *output) {
    (void)surface;
    App *app = (App *)data;
    if (app) app->entered_output = output;
}

static void surface_leave(void *data, struct wl_surface *surface, struct wl_output *output) {
    (void)surface;
    App *app = (App *)data;
    if (app && app->entered_output == output) app->entered_output = NULL;
}

static void surface_preferred_buffer_scale(void *data, struct wl_surface *surface, int32_t factor) {
    (void)data; (void)surface; (void)factor;
}

static void surface_preferred_buffer_transform(void *data, struct wl_surface *surface, uint32_t transform) {
    (void)data; (void)surface; (void)transform;
}

static const struct wl_surface_listener surface_listener = {
    surface_enter, surface_leave,
    surface_preferred_buffer_scale, surface_preferred_buffer_transform
};

static void buffer_release(void *data, struct wl_buffer *buffer) {
    App *app = (App *)data;
    if (!app) return;
    for (int i = 0; i < 2; i++) {
        if (app->buffers[i] == buffer) app->buf_free[i] = 1;
    }
}

static const struct wl_buffer_listener buffer_listener = {
    buffer_release
};

static void frame_done(void *data, struct wl_callback *cb, uint32_t time_ms) {
    (void)time_ms;
    App *app = (App *)data;
    if (cb) wl_callback_destroy(cb);
    if (!app) return;
    if (app->frame_cb == cb) app->frame_cb = NULL;
    app->frame_ready = 1;
}

static const struct wl_callback_listener frame_listener = {
    frame_done
};

static void free_buffers(App *app) {
    for (int i = 0; i < 2; i++) {
        if (app->buffers[i]) {
            wl_buffer_destroy(app->buffers[i]);
            app->buffers[i] = NULL;
        }
        if (app->pixels[i]) {
            munmap(app->pixels[i], app->bytes[i]);
            app->pixels[i] = NULL;
        }
        app->bytes[i] = 0;
        app->buf_free[i] = 0;
        app->buf_full[i] = 0;
        free(app->buf_prev[i]);
        app->buf_prev[i] = NULL;
        app->buf_snap[i] = 0;
    }
    app->last_index = -1;
}

static int create_shm_buffer(App *app, int idx, int w, int h) {
    if (!app->shm || w <= 0 || h <= 0) return -1;
    size_t bytes = (size_t)w * (size_t)h * 4u;
    if (bytes > MIRA_LIVE_MAX_BUFFER_BYTES || bytes > (size_t)INT32_MAX) return -1;

    int fd = -1;
    for (int attempt = 0; attempt < 16 && fd < 0; attempt++) {
        char name[64];
        snprintf(name, sizeof(name), "/atlas-bg-%ld-%d-%u",
                 (long)getpid(), idx, (unsigned)(app->buffer_serial++));
        fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            shm_unlink(name);
        } else if (errno != EEXIST) {
            break;
        }
    }
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)bytes) != 0) {
        close(fd);
        return -1;
    }
    void *map = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        return -1;
    }
    struct wl_shm_pool *pool = wl_shm_create_pool(app->shm, fd, (int32_t)bytes);
    if (!pool) {
        munmap(map, bytes);
        close(fd);
        return -1;
    }
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, w, h, w * 4,
                                                         WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    if (!buffer) {
        munmap(map, bytes);
        return -1;
    }
    wl_buffer_add_listener(buffer, &buffer_listener, app);
    app->buffers[idx] = buffer;
    app->pixels[idx] = (uint32_t *)map;
    app->bytes[idx] = bytes;
    app->buf_free[idx] = 1;
    app->buf_full[idx] = 1;
    return 0;
}

static void write_pidfile_and_status(App *app) {
    if (!app || app->pid_written) return;
    if (!app->pid_path) app->pid_path = mira_live_pid_path();
    if (app->pid_path) {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "%ld\n", (long)getpid());
        if (n > 0 && (size_t)n < sizeof(buf)) {
            if (mira_write_atomic(app->pid_path, buf, (size_t)n, 0644) == 0) {
                app->pid_written = 1;
            }
        }
    }
    const MiraSceneInfo *info = mira_live_scene_info(app->scene);
    MiraStatus st;
    memset(&st, 0, sizeof(st));
    st.present = 1;
    st.wallpaper = app->wallpaper ? app->wallpaper : "";
    st.theme = app->theme ? app->theme : "";
    st.variant = app->variant ? app->variant : "";
    st.count = app->status_count;
    st.view = "live";
    st.state = "live";
    st.live_scene = info ? info->id : "";
    st.scheme = app->scheme == MIRA_LIVE_SCHEME_MONO ? "mono" : "auto";
    st.last_action = "live";
    st.updated = (long)time(NULL);
    (void)mira_status_write(&st);
}

static void remove_pidfile_if_ours(App *app) {
    if (!app || !app->pid_written || !app->pid_path) return;
    char *data = mira_read_small(app->pid_path, 64, NULL);
    if (!data) return;
    char *end = NULL;
    long pid = strtol(data, &end, 10);
    free(data);
    if (pid == (long)getpid()) {
        unlink(app->pid_path);
    }
}

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls,
                            uint32_t serial, uint32_t width, uint32_t height) {
    App *app = (App *)data;
    if (!app || !ls) return;
    zwlr_layer_surface_v1_ack_configure(ls, serial);

    int w = width > 0u ? (int)width : (app->mode_w > 0 ? app->mode_w : 1280);
    int h = height > 0u ? (int)height : (app->mode_h > 0 ? app->mode_h : 720);
    if (w <= 0) w = 1280;
    if (h <= 0) h = 720;
    if (w > 16384) w = 16384;
    if (h > 16384) h = 16384;

    int scale = app->output_scale;
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;

    long long pw = (long long)w * (long long)scale;
    long long ph = (long long)h * (long long)scale;
    if (pw <= 0 || ph <= 0) return;
    if ((unsigned long long)pw * (unsigned long long)ph * 4ull > 64ull * 1024ull * 1024ull) {
        fprintf(stderr, "atlas-bg: surface too large (%dx%d at scale %d)\n", w, h, scale);
        return;
    }

    int cols = (int)(pw / MIRA_CELL_W);
    int rows = (int)(ph / MIRA_CELL_H);
    if (cols < 1) cols = 1;
    if (rows < 1) rows = 1;
    long long pixel_w_ll = (long long)cols * MIRA_CELL_W;
    long long pixel_h_ll = (long long)rows * MIRA_CELL_H;
    if (pixel_w_ll > INT_MAX || pixel_h_ll > INT_MAX) return;
    int pixel_w = (int)pixel_w_ll;
    int pixel_h = (int)pixel_h_ll;

    if (app->configured && app->width == w && app->height == h && app->scale == scale &&
        app->pixel_w == pixel_w && app->pixel_h == pixel_h &&
        app->buffers[0] && app->buffers[1]) {
        return;
    }

    free_buffers(app);
    int dims_changed = (app->grid.cur == NULL || app->grid.cols != cols || app->grid.rows != rows);
    if (dims_changed) {
        mira_grid_free(&app->grid);
        if (mira_grid_init(&app->grid, cols, rows) != 0) {
            app->configured = 0;
            fprintf(stderr, "atlas-bg: cannot allocate %dx%d cell grid\n", cols, rows);
            return;
        }
    } else {
        mira_grid_clear(&app->grid);
    }

    app->width = w;
    app->height = h;
    app->scale = scale;
    app->pixel_w = pixel_w;
    app->pixel_h = pixel_h;
    app->cols = cols;
    app->rows = rows;

    if (create_shm_buffer(app, 0, pixel_w, pixel_h) != 0 ||
        create_shm_buffer(app, 1, pixel_w, pixel_h) != 0) {
        free_buffers(app);
        app->configured = 0;
        fprintf(stderr, "atlas-bg: cannot allocate Wayland shm buffers\n");
        return;
    }
    if (app->surface) wl_surface_set_buffer_scale(app->surface, app->scale);
    app->configured = 1;
    app->last_frame = 0.0;
    if (app->frame_cb == NULL) app->frame_ready = 1;
    write_pidfile_and_status(app);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
    (void)ls;
    App *app = (App *)data;
    if (!app) return;
    app->closed = 1;
    app->running = 0;
}

static const struct zwlr_layer_surface_v1_listener layer_surface_listener = {
    layer_configure, layer_closed
};

static void registry_global(void *data, struct wl_registry *registry, uint32_t name,
                            const char *interface, uint32_t version) {
    App *app = (App *)data;
    if (!app || !registry || !interface) return;
    if (strcmp(interface, wl_compositor_interface.name) == 0 && !app->compositor) {
        uint32_t v = version > 4u ? 4u : version;
        if (v >= 1u) app->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, v);
    } else if (strcmp(interface, wl_shm_interface.name) == 0 && !app->shm) {
        app->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    } else if (strcmp(interface, zwlr_layer_shell_v1_interface.name) == 0 && !app->layer_shell) {
        uint32_t v = version;
        if (v < 1u) v = 1u;
        if (v > 4u) v = 4u;
        app->layer_shell = wl_registry_bind(registry, name, &zwlr_layer_shell_v1_interface, v);
    } else if (strcmp(interface, wl_output_interface.name) == 0 && !app->output) {
        uint32_t v = version;
        if (v < 1u) v = 1u;
        if (v > 2u) v = 2u;
        app->output = wl_registry_bind(registry, name, &wl_output_interface, v);
        if (app->output) wl_output_add_listener(app->output, &output_listener, app);
    }
}

static void registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
    (void)data; (void)registry; (void)name;
}

static const struct wl_registry_listener registry_listener = {
    registry_global, registry_global_remove
};

/* ------------------------------------------------------------------ */
/* Rendering                                                           */
/* ------------------------------------------------------------------ */

static void damage_buffer(App *app, int x, int y, int w, int h) {
    if (!app->surface || w <= 0 || h <= 0) return;
    if (wl_surface_get_version(app->surface) >= 4) {
        wl_surface_damage_buffer(app->surface, x, y, w, h);
    } else {
        int s = app->scale > 0 ? app->scale : 1;
        wl_surface_damage(app->surface, x / s, y / s,
                          (w + s - 1) / s, (h + s - 1) / s);
    }
}

static int any_buffer_free(const App *app) {
    return (app->buffers[0] && app->buf_free[0]) || (app->buffers[1] && app->buf_free[1]);
}

/* Returns 1 when a frame was submitted, 0 when skipped (busy), -1 on fatal error. */
static int render_frame(App *app, double now) {
    if (!app->configured || app->closed || app->pixel_w < 1 || app->pixel_h < 1) return 0;
    if (!app->buffers[0] || !app->buffers[1] || !app->surface) return -1;

    int idx = (app->last_index == 0) ? 1 : 0;
    if (!app->buf_free[idx]) {
        int other = 1 - idx;
        if (app->buf_free[other]) {
            idx = other;
        } else {
            return 0;
        }
    }

    double dt = 0.0;
    if (!app->have_tick) {
        app->have_tick = 1;
        app->last_tick = now;
    } else {
        dt = now - app->last_tick;
        app->last_tick = now;
    }
    mira_live_step(&app->state, dt);
    mira_live_draw(&app->state, &app->grid);
    mira_render_prepare(&app->colors);

    uint32_t *dst = app->pixels[idx];
    size_t ncell = (size_t)app->grid.cols * (size_t)app->grid.rows;
    if (!app->buf_prev[idx] && ncell > 0) {
        app->buf_prev[idx] = (MiraCell *)malloc(ncell * sizeof(MiraCell));
        app->buf_snap[idx] = 0;
    }
    MiraCell *snap = app->buf_prev[idx];
    if (!app->buf_full[idx] && app->buf_snap[idx] && snap) {
        /* Two buffers alternate: compare against what was last drawn into THIS
         * buffer, otherwise unchanged cells revert to stale pixels. */
        MiraDamage dm[MIRA_LIVE_DAMAGE_MAX];
        int nd = mira_render_dirty_against(&app->grid, snap, &app->colors, dst, app->pixel_w,
                                           dm, MIRA_LIVE_DAMAGE_MAX);
        if (nd < 0) nd = 0;
        for (int i = 0; i < nd; i++) {
            damage_buffer(app, dm[i].x, dm[i].y, dm[i].w, dm[i].h);
        }
    } else {
        mira_render_full(&app->grid, &app->colors, dst, app->pixel_w);
        damage_buffer(app, 0, 0, app->pixel_w, app->pixel_h);
        app->buf_full[idx] = 0;
    }
    if (snap && ncell > 0) {
        memcpy(snap, app->grid.cur, ncell * sizeof(MiraCell));
        app->buf_snap[idx] = 1;
    }
    mira_grid_sync(&app->grid);

    wl_surface_attach(app->surface, app->buffers[idx], 0, 0);
    wl_surface_set_buffer_scale(app->surface, app->scale);
    if (app->frame_cb == NULL) {
        app->frame_cb = wl_surface_frame(app->surface);
        if (app->frame_cb) {
            wl_callback_add_listener(app->frame_cb, &frame_listener, app);
            app->frame_ready = 0;
        } else {
            app->frame_ready = 1;
        }
    }
    wl_surface_commit(app->surface);
    app->buf_free[idx] = 0;
    app->last_index = idx;
    app->last_frame = now;
    return 1;
}

static int compute_timeout_ms(const App *app, double now) {
    if (!app->configured || app->closed || !app->frame_ready) return 100;
    if (!any_buffer_free(app)) return 100;
    double interval = 1.0 / (double)(app->fps > 0 ? app->fps : 24);
    double elapsed = now - app->last_frame;
    if (elapsed < 0.0) elapsed = 0.0;
    double remain = interval - elapsed;
    if (remain <= 0.0) return 0;
    int ms = (int)(remain * 1000.0);
    if (ms < 0) ms = 0;
    if (ms > 100) ms = 100;
    return ms;
}

/* ------------------------------------------------------------------ */
/* Cleanup                                                             */
/* ------------------------------------------------------------------ */

static void app_cleanup(App *app) {
    if (!app) return;
    remove_pidfile_if_ours(app);
    if (app->frame_cb) {
        wl_callback_destroy(app->frame_cb);
        app->frame_cb = NULL;
    }
    free_buffers(app);
    mira_grid_free(&app->grid);
    if (app->layer_surface) {
        zwlr_layer_surface_v1_destroy(app->layer_surface);
        app->layer_surface = NULL;
    }
    if (app->surface) {
        wl_surface_destroy(app->surface);
        app->surface = NULL;
    }
    if (app->output) {
        if (wl_output_get_version(app->output) >= 3) wl_output_release(app->output);
        else wl_output_destroy(app->output);
        app->output = NULL;
    }
    if (app->layer_shell) {
        if (wl_proxy_get_version((struct wl_proxy *)app->layer_shell) >= 3)
            zwlr_layer_shell_v1_destroy(app->layer_shell);
        else
            wl_proxy_destroy((struct wl_proxy *)app->layer_shell);
        app->layer_shell = NULL;
    }
    if (app->shm) {
        wl_shm_destroy(app->shm);
        app->shm = NULL;
    }
    if (app->compositor) {
        wl_compositor_destroy(app->compositor);
        app->compositor = NULL;
    }
    if (app->registry) {
        wl_registry_destroy(app->registry);
        app->registry = NULL;
    }
    if (app->display) {
        wl_display_flush(app->display);
        wl_display_disconnect(app->display);
        app->display = NULL;
    }
    if (app->sig_pipe[0] >= 0) close(app->sig_pipe[0]);
    if (app->sig_pipe[1] >= 0) close(app->sig_pipe[1]);
    app->sig_pipe[0] = app->sig_pipe[1] = -1;
    if (app->sig_installed) restore_signals();
    if (app->pid_path) {
        free(app->pid_path);
        app->pid_path = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Entry point                                                         */
/* ------------------------------------------------------------------ */

int mira_live_wayland_run(int scene, int fps, int scheme) {
    if (mira_live_scene_index(mira_live_scene_info(scene) ? mira_live_scene_info(scene)->id : "") != scene ||
        mira_live_scene_info(scene) == NULL) {
        fprintf(stderr, "atlas-bg: unknown live scene %d\n", scene);
        return 1;
    }
    if (fps <= 0) fps = 24;
    if (fps < 1) fps = 1;
    if (fps > 60) fps = 60;
    if (scheme != MIRA_LIVE_SCHEME_AUTO && scheme != MIRA_LIVE_SCHEME_MONO) scheme = MIRA_LIVE_SCHEME_AUTO;

    MiraConfig cfg;
    mira_config_load(&cfg);

    char *wallpaper = mira_active_wallpaper();
    char *theme = NULL;
    char *variant = NULL;
    MiraPalette pal;
    memset(&pal, 0, sizeof(pal));
    int have_pal = 0;
    if (wallpaper) {
        theme = mira_theme_for_path(wallpaper, cfg.wallpaper_dir, &variant);
        if (theme && theme[0]) {
            if (mira_palette_for(theme, variant, &pal) == 0) have_pal = 1;
        }
    }
    MiraLiveColors colors;
    memset(&colors, 0, sizeof(colors));
    mira_live_colors_for_scheme(have_pal ? &pal : NULL, scheme, &colors);
    mira_palette_free(&pal);

    size_t count = 0;
    MiraWallpaperList list;
    memset(&list, 0, sizeof(list));
    if (cfg.wallpaper_dir && mira_scan_wallpapers(cfg.wallpaper_dir, &list) == 0) {
        count = list.count;
    }
    mira_wallpaper_list_free(&list);
    mira_config_free(&cfg);

    if (!wallpaper) wallpaper = mira_strdup("");
    if (!theme) theme = mira_strdup("");
    if (!variant) variant = mira_strdup("");
    if (!wallpaper || !theme || !variant) {
        free(wallpaper);
        free(theme);
        free(variant);
        fprintf(stderr, "atlas-bg: out of memory\n");
        return 1;
    }

    App app;
    memset(&app, 0, sizeof(app));
    app.sig_pipe[0] = app.sig_pipe[1] = -1;
    app.colors = colors;
    app.scene = scene;
    app.fps = fps;
    app.scheme = scheme;
    app.wallpaper = wallpaper;
    app.theme = theme;
    app.variant = variant;
    app.status_count = count;
    app.output_scale = 1;
    app.scale = 1;
    app.last_index = -1;
    app.running = 1;

    int rc = 1;
    int clean_exit = 0;

    app.display = wl_display_connect(NULL);
    if (!app.display) {
        fprintf(stderr, "atlas-bg: cannot connect to Wayland display\n");
        goto done;
    }

    if (make_signal_pipe(app.sig_pipe) != 0) {
        fprintf(stderr, "atlas-bg: cannot create signal pipe\n");
        goto done;
    }
    if (install_signals(app.sig_pipe[1]) != 0) {
        fprintf(stderr, "atlas-bg: cannot install signal handlers\n");
        goto done;
    }
    app.sig_installed = 1;

    app.registry = wl_display_get_registry(app.display);
    if (!app.registry) {
        fprintf(stderr, "atlas-bg: cannot get Wayland registry\n");
        goto done;
    }
    wl_registry_add_listener(app.registry, &registry_listener, &app);
    if (wl_display_roundtrip(app.display) < 0) {
        if (g_stop) { clean_exit = 1; rc = 0; goto done; }
        fprintf(stderr, "atlas-bg: Wayland roundtrip failed\n");
        goto done;
    }
    if (!app.compositor || !app.shm) {
        fprintf(stderr, "atlas-bg: Wayland compositor is missing wl_compositor or wl_shm\n");
        goto done;
    }
    if (!app.layer_shell) {
        fprintf(stderr, "atlas-bg: Wayland compositor does not support wlr-layer-shell\n");
        goto done;
    }
    if (app.output) {
        if (wl_display_roundtrip(app.display) < 0) {
            if (g_stop) { clean_exit = 1; rc = 0; goto done; }
            fprintf(stderr, "atlas-bg: Wayland roundtrip failed\n");
            goto done;
        }
    }

    app.surface = wl_compositor_create_surface(app.compositor);
    if (!app.surface) {
        fprintf(stderr, "atlas-bg: cannot create Wayland surface\n");
        goto done;
    }
    wl_surface_add_listener(app.surface, &surface_listener, &app);

    app.layer_surface = zwlr_layer_shell_v1_get_layer_surface(
        app.layer_shell, app.surface, NULL, ZWLR_LAYER_SHELL_V1_LAYER_BACKGROUND,
        "atlas-bg-live");
    if (!app.layer_surface) {
        fprintf(stderr, "atlas-bg: cannot create layer-shell surface\n");
        goto done;
    }
    zwlr_layer_surface_v1_add_listener(app.layer_surface, &layer_surface_listener, &app);
    zwlr_layer_surface_v1_set_size(app.layer_surface, 0, 0);
    zwlr_layer_surface_v1_set_anchor(app.layer_surface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(app.layer_surface, -1);
    zwlr_layer_surface_v1_set_keyboard_interactivity(
        app.layer_surface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_NONE);

    struct wl_region *empty_region = wl_compositor_create_region(app.compositor);
    if (empty_region) {
        wl_surface_set_input_region(app.surface, empty_region);
        wl_region_destroy(empty_region);
    }
    wl_surface_commit(app.surface);

    mira_live_init(&app.state, scene, (uint32_t)time(NULL) ^ ((uint32_t)getpid() << 16));
    app.state.scheme = scheme;

    while (app.running) {
        if (g_stop) { clean_exit = 1; break; }
        if (wl_display_dispatch_pending(app.display) < 0) {
            if (g_stop) clean_exit = 1;
            break;
        }
        if (wl_display_flush(app.display) < 0 && errno != EAGAIN) {
            if (g_stop) clean_exit = 1;
            break;
        }
        if (wl_display_prepare_read(app.display) != 0) {
            continue;
        }

        struct pollfd pfds[2];
        memset(pfds, 0, sizeof(pfds));
        pfds[0].fd = wl_display_get_fd(app.display);
        pfds[0].events = POLLIN;
        pfds[1].fd = app.sig_pipe[0];
        pfds[1].events = POLLIN;
        int timeout = compute_timeout_ms(&app, now_seconds());
        int pr = poll(pfds, 2, timeout);
        if (pr < 0) {
            wl_display_cancel_read(app.display);
            if (errno == EINTR) continue;
            break;
        }
        if (pfds[0].revents & POLLIN) {
            if (wl_display_read_events(app.display) < 0) {
                if (g_stop) clean_exit = 1;
                break;
            }
        } else {
            wl_display_cancel_read(app.display);
        }
        if (pfds[1].revents & POLLIN) {
            drain_signal_pipe(app.sig_pipe[0]);
            if (g_stop) { clean_exit = 1; break; }
        }
        if (pfds[0].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            clean_exit = 1;
            break;
        }
        if (wl_display_dispatch_pending(app.display) < 0) {
            if (g_stop) clean_exit = 1;
            break;
        }
        if (!app.running) {
            if (!app.closed && g_stop) clean_exit = 1;
            break;
        }
        if (app.configured && !app.closed && app.frame_ready) {
            double now = now_seconds();
            double interval = 1.0 / (double)app.fps;
            if (now - app.last_frame >= interval - 1e-9) {
                int rr = render_frame(&app, now);
                if (rr < 0) break;
            }
        }
    }

    if (g_stop && !app.closed) clean_exit = 1;
    rc = clean_exit ? 0 : rc;

done:
    app_cleanup(&app);
    free(wallpaper);
    free(theme);
    free(variant);
    return rc;
}
