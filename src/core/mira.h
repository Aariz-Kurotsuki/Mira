#ifndef MIRA_CORE_H
#define MIRA_CORE_H

#include <stddef.h>
#include <stdio.h>

#define MIRA_VERSION "0.1.0"
#define MIRA_NODE "atlas-bg"
#define MIRA_CONTRACT 1

typedef struct {
    char *path;
    char *name;
    char *theme;
    char *variant;
} MiraWallpaper;

typedef struct {
    MiraWallpaper *items;
    size_t count;
} MiraWallpaperList;

typedef struct {
    char *background;
    char *surface;
    char *surface_container;
    char *surface_high;
    char *foreground;
    char *muted;
    char *outline;
    char *accent;
    char *accent_fg;
    char *red;
    char *green;
    char *cyan;
    char *magenta;
    char *yellow;
    char *blue;
    char *orange;
} MiraPalette;

typedef struct {
    char *wallpaper_dir;
    int show_launchers;
    int window_width;
    int window_height;
    int live_scheme;        /* 0 = theme colours (auto), 1 = black & white (mono) */
} MiraConfig;

typedef struct {
    int present;
    const char *wallpaper;
    const char *theme;
    const char *variant;
    size_t count;
    const char *view;
    const char *state;
    const char *live_scene;
    const char *scheme;     /* "auto" or "mono" */
    const char *last_action;
    long updated;
} MiraStatus;

/* Paths and safe file helpers */
char *mira_cache_dir(void);
char *mira_config_dir(void);
char *mira_state_path(void);
char *mira_default_wallpaper_dir(void);
char *mira_path_join(const char *a, const char *b);
char *mira_fmt(const char *fmt, ...);
char *mira_strdup(const char *s);
char *mira_strdup_lower(const char *s);
char *mira_strdup_trim(const char *s);
char *mira_realpath_dup(const char *path);
int mira_mkdir_p(const char *path, unsigned mode);
int mira_write_atomic(const char *path, const void *data, size_t len, unsigned mode);
char *mira_read_small(const char *path, size_t max_len, size_t *len_out);
int mira_path_is_regular(const char *path);
int mira_path_is_executable(const char *path);
int mira_is_image_path(const char *path);

/* Wallpaper library */
void mira_wallpaper_list_free(MiraWallpaperList *list);
int mira_scan_wallpapers(const char *root, MiraWallpaperList *out);
const MiraWallpaper *mira_find_by_path(const MiraWallpaperList *list, const char *path);
char *mira_active_wallpaper(void);
char *mira_theme_for_path(const char *path, const char *root, char **variant_out);

/* Theme palette sync */
void mira_palette_free(MiraPalette *p);
void mira_palette_default(MiraPalette *p);
int mira_palette_for(const char *theme, const char *variant, MiraPalette *p);
int mira_palette_parse_line(MiraPalette *p, const char *key, const char *value);
int mira_palette_is_light(const MiraPalette *p);

/* Config (optional key=value, unknown keys ignored) */
void mira_config_default(MiraConfig *c);
void mira_config_free(MiraConfig *c);
void mira_config_load(MiraConfig *c);
int mira_config_set_live_scheme(int scheme); /* persist live_scheme, preserving other keys */

/* Actions */
int mira_apply_wallpaper(const char *path, char **message_out);
int mira_reload_mango(void);
void mira_stop_swaybg(void);

/* Live wallpaper process tracking (pidfile + /proc verification) */
char *mira_live_pid_path(void);
int mira_live_running(void);
int mira_live_stop(void);
char *mira_status_live_scene(void); /* scene id from status.json when a live scene ran, else NULL */

/* Constellation state (atomic, versioned JSON) */
int mira_status_write(const MiraStatus *st);
int mira_status_remove(void);
int mira_status_print_json(void);

/* Small JSON string writer shared by status + UI */
void mira_json_puts(FILE *f, const char *s);

#endif
