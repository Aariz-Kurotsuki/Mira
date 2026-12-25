#include "core/mira.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

/* ------------------------------------------------------------------ */
/* Strings and paths                                                   */
/* ------------------------------------------------------------------ */

char *mira_strdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *p = malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, s, n + 1);
    return p;
}

char *mira_fmt(const char *fmt, ...) {
    if (!fmt) return NULL;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return NULL;
    }
    char *buf = malloc((size_t)n + 1);
    if (buf) vsnprintf(buf, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    return buf;
}

char *mira_strdup_lower(const char *s) {
    char *p = mira_strdup(s ? s : "");
    if (!p) return NULL;
    for (char *q = p; *q; q++) *q = (char)tolower((unsigned char)*q);
    return p;
}

char *mira_strdup_trim(const char *s) {
    if (!s) return mira_strdup("");
    while (*s && isspace((unsigned char)*s)) s++;
    const char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) e--;
    char *p = malloc((size_t)(e - s) + 1);
    if (!p) return NULL;
    memcpy(p, s, (size_t)(e - s));
    p[e - s] = '\0';
    return p;
}

char *mira_path_join(const char *a, const char *b) {
    if (!a || !b) return NULL;
    size_t la = strlen(a), lb = strlen(b);
    int slash = (la > 0 && a[la - 1] != '/') ? 1 : 0;
    char *p = malloc(la + (size_t)slash + lb + 1);
    if (!p) return NULL;
    memcpy(p, a, la);
    size_t pos = la;
    if (slash) p[pos++] = '/';
    memcpy(p + pos, b, lb + 1);
    return p;
}

char *mira_realpath_dup(const char *path) {
    if (!path || !path[0]) return NULL;
    char buf[PATH_MAX];
    if (!realpath(path, buf)) return NULL;
    return mira_strdup(buf);
}

static char *env_dup(const char *name) {
    const char *v = getenv(name);
    if (!v || !v[0]) return NULL;
    return mira_strdup(v);
}

static char *home_dir(void) {
    char *h = env_dup("HOME");
    if (h) return h;
    return mira_strdup("/tmp");
}

char *mira_cache_dir(void) {
    char *root = env_dup("MIRA_CACHE_DIR");
    if (root) return root;
    root = env_dup("ATLAS_CACHE_DIR");
    if (root) return mira_path_join(root, MIRA_NODE);
    root = env_dup("XDG_CACHE_HOME");
    if (root) {
        char *p = mira_path_join(root, MIRA_NODE);
        free(root);
        return p;
    }
    char *h = home_dir();
    char *base = mira_path_join(h, ".cache");
    free(h);
    if (!base) return NULL;
    char *p = mira_path_join(base, MIRA_NODE);
    free(base);
    return p;
}

char *mira_config_dir(void) {
    char *root = env_dup("MIRA_CONFIG_DIR");
    if (root) return root;
    root = env_dup("XDG_CONFIG_HOME");
    if (root) {
        char *p = mira_path_join(root, MIRA_NODE);
        free(root);
        return p;
    }
    char *h = home_dir();
    char *base = mira_path_join(h, ".config");
    free(h);
    if (!base) return NULL;
    char *p = mira_path_join(base, MIRA_NODE);
    free(base);
    return p;
}

char *mira_state_path(void) {
    char *dir = mira_cache_dir();
    if (!dir) return NULL;
    char *p = mira_path_join(dir, "status.json");
    free(dir);
    return p;
}

char *mira_default_wallpaper_dir(void) {
    char *h = home_dir();
    char *p = mira_path_join(h, "Pictures/Wallpapers");
    free(h);
    return p;
}

int mira_mkdir_p(const char *path, unsigned mode) {
    if (!path || !path[0]) return -1;
    char *tmp = mira_strdup(path);
    if (!tmp) return -1;
    size_t len = strlen(tmp);
    while (len > 1 && tmp[len - 1] == '/') tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p != '/') continue;
        *p = '\0';
        if (mkdir(tmp, (mode_t)mode) != 0 && errno != EEXIST) {
            free(tmp);
            return -1;
        }
        *p = '/';
    }
    int rc = 0;
    if (mkdir(tmp, (mode_t)mode) != 0 && errno != EEXIST) rc = -1;
    free(tmp);
    return rc;
}

static char *dirname_dup(const char *path) {
    const char *slash = strrchr(path, '/');
    if (!slash) return mira_strdup(".");
    if (slash == path) return mira_strdup("/");
    size_t n = (size_t)(slash - path);
    char *p = malloc(n + 1);
    if (!p) return NULL;
    memcpy(p, path, n);
    p[n] = '\0';
    return p;
}

int mira_write_atomic(const char *path, const void *data, size_t len, unsigned mode) {
    if (!path || !path[0] || (!data && len > 0)) return -1;
    char *dir = dirname_dup(path);
    if (!dir) return -1;
    if (mira_mkdir_p(dir, 0700) != 0) {
        free(dir);
        return -1;
    }
    free(dir);
    char *tmp = mira_fmt("%s.tmp.%ld.%ld", path, (long)getpid(), (long)time(NULL));
    if (!tmp) return -1;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, (mode_t)(mode ? mode : 0600));
    if (fd < 0) {
        free(tmp);
        return -1;
    }
    const unsigned char *p = data;
    size_t off = 0;
    int ok = 1;
    while (off < len) {
        ssize_t w = write(fd, p + off, len - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ok = 0;
            break;
        }
        off += (size_t)w;
    }
    if (ok && fsync(fd) != 0) ok = 0;
    if (close(fd) != 0) ok = 0;
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        free(tmp);
        return -1;
    }
    free(tmp);
    return 0;
}

char *mira_read_small(const char *path, size_t max_len, size_t *len_out) {
    if (len_out) *len_out = 0;
    if (!path) return NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return NULL;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        close(fd);
        return NULL;
    }
    /* Regular files know their size; procfs/sysfs pseudo-files report 0 and are
       bounded by max_len while reading. */
    size_t alloc = 0;
    if (st.st_size > 0) {
        if ((uintmax_t)st.st_size > (uintmax_t)max_len) {
            close(fd);
            return NULL;
        }
        alloc = (size_t)st.st_size;
    } else {
        alloc = max_len;
    }
    char *buf = malloc(alloc + 2);
    if (!buf) {
        close(fd);
        return NULL;
    }
    size_t off = 0;
    for (;;) {
        size_t room = alloc + 1 - off;
        ssize_t r = read(fd, buf + off, room);
        if (r < 0) {
            if (errno == EINTR) continue;
            free(buf);
            close(fd);
            return NULL;
        }
        if (r == 0) break;
        off += (size_t)r;
        if (off > max_len) {
            free(buf);
            close(fd);
            return NULL;
        }
    }
    close(fd);
    buf[off] = '\0';
    if (len_out) *len_out = off;
    return buf;
}

int mira_path_is_regular(const char *path) {
    if (!path || !path[0]) return 0;
    struct stat st;
    if (stat(path, &st) != 0) return 0;
    return S_ISREG(st.st_mode) ? 1 : 0;
}

int mira_path_is_executable(const char *path) {
    if (!path || !path[0]) return 0;
    return (access(path, X_OK) == 0 && mira_path_is_regular(path)) ? 1 : 0;
}

int mira_is_image_path(const char *path) {
    if (!path) return 0;
    const char *dot = strrchr(path, '.');
    if (!dot) return 0;
    static const char *const exts[] = {
        ".png", ".jpg", ".jpeg", ".webp", ".bmp", ".tif", ".tiff", ".gif", NULL
    };
    for (int i = 0; exts[i]; i++) {
        if (strcasecmp(dot, exts[i]) == 0) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Wallpaper library                                                   */
/* ------------------------------------------------------------------ */

static void wallpaper_free(MiraWallpaper *w) {
    if (!w) return;
    free(w->path);
    free(w->name);
    free(w->theme);
    free(w->variant);
    w->path = w->name = w->theme = w->variant = NULL;
}

void mira_wallpaper_list_free(MiraWallpaperList *list) {
    if (!list) return;
    for (size_t i = 0; i < list->count; i++) wallpaper_free(&list->items[i]);
    free(list->items);
    list->items = NULL;
    list->count = 0;
}

static char *normalize_theme(const char *s) {
    char *low = mira_strdup_lower(s ? s : "");
    if (!low) return NULL;
    for (char *p = low; *p; p++) {
        if (*p == '_' || isspace((unsigned char)*p)) *p = '-';
    }
    return low;
}

static int wallpaper_add(MiraWallpaperList *list, MiraWallpaper *w) {
    MiraWallpaper *n = realloc(list->items, (list->count + 1) * sizeof(*n));
    if (!n) return -1;
    list->items = n;
    list->items[list->count++] = *w;
    return 0;
}

static int scan_dir(const char *root, const char *rel, int depth, MiraWallpaperList *out, size_t limit) {
    if (out->count >= limit) return 0;
    char *abs = (rel && rel[0]) ? mira_path_join(root, rel) : mira_strdup(root);
    if (!abs) return -1;
    DIR *d = opendir(abs);
    if (!d) {
        free(abs);
        return 0;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL && out->count < limit) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0) continue;
        if (de->d_name[0] == '.') continue;
        char *child_rel = (rel && rel[0]) ? mira_path_join(rel, de->d_name) : mira_strdup(de->d_name);
        if (!child_rel) continue;
        char *child_abs = mira_path_join(root, child_rel);
        if (!child_abs) {
            free(child_rel);
            continue;
        }
        struct stat st;
        if (lstat(child_abs, &st) == 0) {
            if (S_ISDIR(st.st_mode) && depth < 3) {
                scan_dir(root, child_rel, depth + 1, out, limit);
            } else if (S_ISREG(st.st_mode) && mira_is_image_path(child_abs)) {
                MiraWallpaper w;
                memset(&w, 0, sizeof(w));
                w.path = mira_strdup(child_abs);
                w.name = mira_strdup(de->d_name);
                if (w.path && w.name) {
                    /* theme = first segment, variant = second segment (if any) */
                    char *copy = mira_strdup(child_rel);
                    if (copy) {
                        char *p = copy;
                        char *slash = strchr(p, '/');
                        if (slash) {
                            *slash = '\0';
                            w.theme = normalize_theme(p);
                            char *v = slash + 1;
                            char *slash2 = strchr(v, '/');
                            if (slash2) *slash2 = '\0';
                            w.variant = normalize_theme(v);
                        } else {
                            w.theme = mira_strdup("");
                            w.variant = mira_strdup("");
                        }
                        free(copy);
                    }
                    if (!w.theme) w.theme = mira_strdup("");
                    if (!w.variant) w.variant = mira_strdup("");
                    if (w.theme && w.variant) {
                        if (wallpaper_add(out, &w) != 0) wallpaper_free(&w);
                    } else {
                        wallpaper_free(&w);
                    }
                } else {
                    wallpaper_free(&w);
                }
            }
        }
        free(child_abs);
        free(child_rel);
    }
    closedir(d);
    free(abs);
    return 0;
}

static int wallpaper_cmp(const void *a, const void *b) {
    const MiraWallpaper *x = a, *y = b;
    int r = strcasecmp(x->theme, y->theme);
    if (r) return r;
    r = strcasecmp(x->variant, y->variant);
    if (r) return r;
    r = strcasecmp(x->name, y->name);
    if (r) return r;
    return strcmp(x->path, y->path);
}

int mira_scan_wallpapers(const char *root, MiraWallpaperList *out) {
    if (!out) return -1;
    out->items = NULL;
    out->count = 0;
    if (!root || !root[0]) return -1;
    scan_dir(root, "", 0, out, 5000);
    if (out->count > 1) qsort(out->items, out->count, sizeof(*out->items), wallpaper_cmp);
    return 0;
}

const MiraWallpaper *mira_find_by_path(const MiraWallpaperList *list, const char *path) {
    if (!list || !path || !path[0]) return NULL;
    char *real = mira_realpath_dup(path);
    for (size_t i = 0; i < list->count; i++) {
        if (strcmp(list->items[i].path, path) == 0) {
            free(real);
            return &list->items[i];
        }
        if (real) {
            char *rp = mira_realpath_dup(list->items[i].path);
            int eq = rp && strcmp(rp, real) == 0;
            free(rp);
            if (eq) {
                free(real);
                return &list->items[i];
            }
        }
    }
    free(real);
    return NULL;
}

static char *read_active_from(const char *cache_root) {
    if (!cache_root || !cache_root[0]) return NULL;
    char *p = mira_path_join(cache_root, "mango-theme/wallpaper");
    if (!p) return NULL;
    char *raw = mira_read_small(p, 8192, NULL);
    free(p);
    if (!raw) return NULL;
    char *trimmed = mira_strdup_trim(raw);
    free(raw);
    if (!trimmed || !trimmed[0]) {
        free(trimmed);
        return NULL;
    }
    int exists = mira_path_is_regular(trimmed);
    if (!exists) {
        free(trimmed);
        return NULL;
    }
    char *real = mira_realpath_dup(trimmed);
    free(trimmed);
    if (real) return real;
    /* keep the original path if realpath fails */
    return NULL;
}

char *mira_active_wallpaper(void) {
    char *roots[4] = { NULL, NULL, NULL, NULL };
    int n = 0;
    char *h = home_dir();
    roots[n++] = env_dup("XDG_CACHE_HOME");
    roots[n++] = mira_path_join(h, ".cache-mango");
    roots[n++] = mira_path_join(h, ".cache");
    free(h);
    char *found = NULL;
    for (int i = 0; i < n && !found; i++) {
        if (!roots[i]) continue;
        found = read_active_from(roots[i]);
    }
    for (int i = 0; i < n; i++) free(roots[i]);
    if (found) return found;

    /* fall back to Mira's own last-known wallpaper in status.json */
    char *sp = mira_state_path();
    if (!sp) return NULL;
    char *json = mira_read_small(sp, 64 * 1024, NULL);
    free(sp);
    if (!json) return NULL;
    const char *key = "\"wallpaper\":\"";
    char *pos = strstr(json, key);
    if (pos) {
        pos += strlen(key);
        char *end = strchr(pos, '"');
        if (end && end > pos) {
            size_t len = (size_t)(end - pos);
            char *path = malloc(len + 1);
            if (path) {
                memcpy(path, pos, len);
                path[len] = '\0';
                if (mira_path_is_regular(path)) found = path;
                else free(path);
            }
        }
    }
    free(json);
    return found;
}

char *mira_theme_for_path(const char *path, const char *root, char **variant_out) {
    if (variant_out) *variant_out = NULL;
    if (!path) return mira_strdup("");
    const char *rel = NULL;
    if (root && root[0]) {
        size_t rl = strlen(root);
        while (rl > 1 && root[rl - 1] == '/') rl--;
        if (strncmp(path, root, rl) == 0 && path[rl] == '/') rel = path + rl + 1;
    }
    if (!rel) {
        const char *marker = "/Wallpapers/";
        const char *m = strstr(path, marker);
        if (m) rel = m + strlen(marker);
    }
    if (!rel || !rel[0]) {
        if (variant_out) *variant_out = mira_strdup("");
        return mira_strdup("");
    }
    char *copy = mira_strdup(rel);
    if (!copy) return NULL;
    char *slash = strchr(copy, '/');
    char *theme = NULL;
    char *variant = NULL;
    if (slash) {
        *slash = '\0';
        theme = normalize_theme(copy);
        char *v = slash + 1;
        char *slash2 = strchr(v, '/');
        if (slash2) *slash2 = '\0';
        variant = normalize_theme(v);
    } else {
        theme = normalize_theme("");
        variant = normalize_theme("");
    }
    free(copy);
    if (variant_out) *variant_out = variant;
    else free(variant);
    return theme;
}

/* ------------------------------------------------------------------ */
/* Theme palette sync                                                  */
/* ------------------------------------------------------------------ */

static void set_str(char **dst, const char *val) {
    if (!dst) return;
    char *n = mira_strdup(val ? val : "");
    if (!n) return;
    free(*dst);
    *dst = n;
}

void mira_palette_free(MiraPalette *p) {
    if (!p) return;
    free(p->background); free(p->surface); free(p->surface_container);
    free(p->surface_high); free(p->foreground); free(p->muted);
    free(p->outline); free(p->accent); free(p->accent_fg);
    free(p->red); free(p->green);
    free(p->cyan); free(p->magenta); free(p->yellow);
    free(p->blue); free(p->orange);
    memset(p, 0, sizeof(*p));
}

void mira_palette_default(MiraPalette *p) {
    if (!p) return;
    memset(p, 0, sizeof(*p));
    set_str(&p->background, "#1a1b26");
    set_str(&p->surface, "#16161e");
    set_str(&p->surface_container, "#24283b");
    set_str(&p->surface_high, "#2f3549");
    set_str(&p->foreground, "#c0caf5");
    set_str(&p->muted, "#7aa2f7");
    set_str(&p->outline, "#414868");
    set_str(&p->accent, "#7aa2f7");
    set_str(&p->accent_fg, "#16161e");
    set_str(&p->red, "#f7768e");
    set_str(&p->green, "#9ece6a");
    set_str(&p->cyan, "#7dcfff");
    set_str(&p->magenta, "#bb9af7");
    set_str(&p->yellow, "#e0af68");
    set_str(&p->blue, "#7aa2f7");
    set_str(&p->orange, "#ff9e64");
}

static const char *palette_field(MiraPalette *p, const char *key) {
    if (strcmp(key, "background") == 0) return p->background;
    if (strcmp(key, "surface") == 0) return p->surface;
    if (strcmp(key, "surface_container") == 0) return p->surface_container;
    if (strcmp(key, "surface_high") == 0) return p->surface_high;
    if (strcmp(key, "foreground") == 0) return p->foreground;
    if (strcmp(key, "muted") == 0) return p->muted;
    if (strcmp(key, "outline") == 0) return p->outline;
    if (strcmp(key, "accent") == 0) return p->accent;
    if (strcmp(key, "accent_fg") == 0) return p->accent_fg;
    if (strcmp(key, "red") == 0) return p->red;
    if (strcmp(key, "green") == 0) return p->green;
    if (strcmp(key, "cyan") == 0) return p->cyan;
    if (strcmp(key, "magenta") == 0) return p->magenta;
    if (strcmp(key, "yellow") == 0) return p->yellow;
    if (strcmp(key, "blue") == 0) return p->blue;
    if (strcmp(key, "orange") == 0) return p->orange;
    return NULL;
}

static int valid_hex_color(const char *v) {
    if (!v || v[0] != '#' || strlen(v) != 7) return 0;
    for (int i = 1; i < 7; i++) {
        if (!isxdigit((unsigned char)v[i])) return 0;
    }
    return 1;
}

int mira_palette_parse_line(MiraPalette *p, const char *key, const char *value) {
    if (!p || !key || !value) return 0;
    /* strip quotes around the value */
    char *val = mira_strdup_trim(value);
    if (!val) return 0;
    size_t n = strlen(val);
    if (n >= 2 && ((val[0] == '"' && val[n - 1] == '"') || (val[0] == '\'' && val[n - 1] == '\''))) {
        memmove(val, val + 1, n - 2);
        val[n - 2] = '\0';
    }
    int applied = 0;
    const char *cur = palette_field(p, key);
    if (cur && valid_hex_color(val)) {
        if (strcmp(key, "background") == 0) set_str(&p->background, val);
        else if (strcmp(key, "surface") == 0) set_str(&p->surface, val);
        else if (strcmp(key, "surface_container") == 0) set_str(&p->surface_container, val);
        else if (strcmp(key, "surface_high") == 0) set_str(&p->surface_high, val);
        else if (strcmp(key, "foreground") == 0) set_str(&p->foreground, val);
        else if (strcmp(key, "muted") == 0) set_str(&p->muted, val);
        else if (strcmp(key, "outline") == 0) set_str(&p->outline, val);
        else if (strcmp(key, "accent") == 0) set_str(&p->accent, val);
        else if (strcmp(key, "accent_fg") == 0) set_str(&p->accent_fg, val);
        else if (strcmp(key, "red") == 0) set_str(&p->red, val);
        else if (strcmp(key, "green") == 0) set_str(&p->green, val);
        else if (strcmp(key, "cyan") == 0) set_str(&p->cyan, val);
        else if (strcmp(key, "magenta") == 0) set_str(&p->magenta, val);
        else if (strcmp(key, "yellow") == 0) set_str(&p->yellow, val);
        else if (strcmp(key, "blue") == 0) set_str(&p->blue, val);
        else if (strcmp(key, "orange") == 0) set_str(&p->orange, val);
        applied = 1;
    }
    free(val);
    return applied;
}

static char *themes_conf_path(void) {
    char *h = home_dir();
    const char *bases[] = { NULL, NULL, NULL };
    char *paths[3] = { NULL, NULL, NULL };
    int n = 0;
    char *xdg = env_dup("XDG_CONFIG_HOME");
    if (xdg) paths[n++] = mira_path_join(xdg, "mango/themes.conf");
    paths[n++] = mira_path_join(h, ".config-mango/mango/themes.conf");
    paths[n++] = mira_path_join(h, ".config/mango/themes.conf");
    (void)bases;
    char *found = NULL;
    for (int i = 0; i < n && !found; i++) {
        if (paths[i] && mira_path_is_regular(paths[i])) found = mira_strdup(paths[i]);
    }
    for (int i = 0; i < n; i++) free(paths[i]);
    free(xdg);
    free(h);
    return found;
}

int mira_palette_for(const char *theme, const char *variant, MiraPalette *p) {
    if (!p) return -1;
    mira_palette_default(p);
    if (!theme || !theme[0]) return -1;
    char *conf = themes_conf_path();
    if (!conf) return -1;
    char *data = mira_read_small(conf, 512 * 1024, NULL);
    free(conf);
    if (!data) return -1;

    char *want_theme = normalize_theme(theme);
    char *want_variant = normalize_theme(variant && variant[0] ? variant : "dark");
    if (!want_theme || !want_variant) {
        free(want_theme); free(want_variant); free(data);
        return -1;
    }
    char *section = mira_fmt("[%s.%s]", want_theme, want_variant);
    free(want_theme); free(want_variant);
    if (!section) { free(data); return -1; }

    int in_section = 0, found = 0;
    char *save = NULL;
    for (char *line = strtok_r(data, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *t = mira_strdup_trim(line);
        if (!t) continue;
        if (!t[0] || t[0] == '#' || t[0] == ';') { free(t); continue; }
        if (t[0] == '[') {
            in_section = (strcmp(t, section) == 0);
            free(t);
            continue;
        }
        if (in_section) {
            /* themes.conf packs several key="value" pairs on one line, ;
             * separated. Split on ';' before parsing each assignment. */
            char *pairs = NULL;
            char *pair = strtok_r(t, ";", &pairs);
            while (pair) {
                char *eq = strchr(pair, '=');
                if (eq) {
                    *eq = '\0';
                    char *k = mira_strdup_trim(pair);
                    char *v = mira_strdup_trim(eq + 1);
                    if (k && v && mira_palette_parse_line(p, k, v)) found = 1;
                    free(k); free(v);
                }
                pair = strtok_r(NULL, ";", &pairs);
            }
        }
        free(t);
    }
    free(section);
    free(data);
    return found ? 0 : -1;
}

static int hex_channel(const char *c) {
    int v = 0;
    for (int i = 0; i < 2; i++) {
        char ch = c[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= ch - '0';
        else if (ch >= 'a' && ch <= 'f') v |= ch - 'a' + 10;
        else if (ch >= 'A' && ch <= 'F') v |= ch - 'A' + 10;
    }
    return v;
}

int mira_palette_is_light(const MiraPalette *p) {
    if (!p || !valid_hex_color(p->background)) return 0;
    int r = hex_channel(p->background + 1);
    int g = hex_channel(p->background + 3);
    int b = hex_channel(p->background + 5);
    return (r * 299 + g * 587 + b * 114) / 1000 > 150;
}

/* ------------------------------------------------------------------ */
/* Config                                                              */
/* ------------------------------------------------------------------ */

void mira_config_default(MiraConfig *c) {
    if (!c) return;
    c->wallpaper_dir = mira_default_wallpaper_dir();
    c->show_launchers = 1;
    c->window_width = 1120;
    c->window_height = 680;
    c->live_scheme = 0;
}

void mira_config_free(MiraConfig *c) {
    if (!c) return;
    free(c->wallpaper_dir);
    c->wallpaper_dir = NULL;
}

void mira_config_load(MiraConfig *c) {
    if (!c) return;
    mira_config_default(c);
    char *dir = mira_config_dir();
    if (!dir) return;
    char *path = mira_path_join(dir, "config.conf");
    free(dir);
    if (!path) return;
    char *data = mira_read_small(path, 64 * 1024, NULL);
    free(path);
    if (!data) return;
    char *save = NULL;
    for (char *line = strtok_r(data, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *t = mira_strdup_trim(line);
        if (!t) continue;
        if (!t[0] || t[0] == '#' || t[0] == ';') { free(t); continue; }
        char *eq = strchr(t, '=');
        if (!eq) { free(t); continue; }
        *eq = '\0';
        char *k = mira_strdup_trim(t);
        char *v = mira_strdup_trim(eq + 1);
        if (k && v) {
            if (strcmp(k, "wallpaper_dir") == 0 && v[0] == '/') {
                free(c->wallpaper_dir);
                c->wallpaper_dir = mira_strdup(v);
            } else if (strcmp(k, "launcher") == 0) {
                c->show_launchers = (strcmp(v, "0") != 0 && strcasecmp(v, "off") != 0 && strcasecmp(v, "false") != 0);
            } else if (strcmp(k, "width") == 0) {
                int n = atoi(v);
                if (n >= 480 && n <= 4096) c->window_width = n;
            } else if (strcmp(k, "height") == 0) {
                int n = atoi(v);
                if (n >= 320 && n <= 4096) c->window_height = n;
            } else if (strcmp(k, "live_scheme") == 0) {
                c->live_scheme = (strcmp(v, "mono") == 0 || strcmp(v, "1") == 0 || strcmp(v, "bw") == 0);
            }
        }
        free(k); free(v); free(t);
    }
    free(data);
}

int mira_config_set_live_scheme(int scheme) {
    char *dir = mira_config_dir();
    if (!dir) return -1;
    if (mira_mkdir_p(dir, 0700) != 0 && !mira_path_is_regular(dir)) {
        /* keep going if the directory already exists */
    }
    char *path = mira_path_join(dir, "config.conf");
    free(dir);
    if (!path) return -1;
    char *old = mira_read_small(path, 64 * 1024, NULL);
    char *out = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&out, &len);
    if (!f) {
        free(old);
        free(path);
        return -1;
    }
    int wrote = 0;
    if (old) {
        char *save = NULL;
        char *copy = mira_strdup(old);
        if (copy) {
            for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
                char *t = mira_strdup_trim(line);
                if (t && (strncmp(t, "live_scheme", 11) == 0)) {
                    char *p = t + 11;
                    while (*p == ' ' || *p == '\t') p++;
                    if (*p == '=') { free(t); continue; }
                }
                free(t);
                fprintf(f, "%s\n", line);
            }
            free(copy);
        }
    }
    fprintf(f, "live_scheme = %s\n", scheme ? "mono" : "auto");
    wrote = 1;
    (void)wrote;
    if (fclose(f) != 0) {
        free(out);
        free(old);
        free(path);
        return -1;
    }
    int rc = mira_write_atomic(path, out, len, 0644);
    free(out);
    free(old);
    free(path);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Actions                                                             */
/* ------------------------------------------------------------------ */

static int spawn_wait(const char *prog, const char *a1, const char *a2,
                      const char *a3, const char *a4, char **message_out) {
    int pipefd[2];
    if (pipe(pipefd) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        close(pipefd[0]); close(pipefd[1]);
        return -1;
    }
    if (pid == 0) {
        close(pipefd[0]);
        dup2(pipefd[1], STDOUT_FILENO);
        dup2(pipefd[1], STDERR_FILENO);
        close(pipefd[1]);
        /* fork-safe: build mutable argv without const casts */
        char *argv[6];
        int argc = 0;
        argv[argc++] = mira_strdup(prog);
        if (a1) argv[argc++] = mira_strdup(a1);
        if (a2) argv[argc++] = mira_strdup(a2);
        if (a3) argv[argc++] = mira_strdup(a3);
        if (a4) argv[argc++] = mira_strdup(a4);
        argv[argc] = NULL;
        if (argv[0]) execvp(argv[0], argv);
        _exit(127);
    }
    close(pipefd[1]);
    char buf[4096];
    size_t used = 0;
    for (;;) {
        ssize_t r = read(pipefd[0], buf + used, sizeof(buf) - 1 - used);
        if (r < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (r == 0) break;
        used += (size_t)r;
        if (used >= sizeof(buf) - 1) break;
    }
    close(pipefd[0]);
    buf[used] = '\0';
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 1;
    if (message_out) *message_out = mira_strdup_trim(buf);
    return code;
}

static char *find_in_path(const char *name) {
    const char *path = getenv("PATH");
    if (!path) return NULL;
    char *copy = mira_strdup(path);
    if (!copy) return NULL;
    char *save = NULL;
    char *found = NULL;
    for (char *dir = strtok_r(copy, ":", &save); dir; dir = strtok_r(NULL, ":", &save)) {
        char *p = mira_path_join(dir, name);
        if (p && mira_path_is_executable(p)) {
            found = p;
            break;
        }
        free(p);
    }
    free(copy);
    return found;
}

void mira_stop_swaybg(void) {
    /* Scan /proc for a process named swaybg and ask it to exit politely. */
    DIR *d = opendir("/proc");
    if (!d) return;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        char *comm = mira_fmt("/proc/%s/comm", de->d_name);
        if (!comm) continue;
        char *name = mira_read_small(comm, 64, NULL);
        free(comm);
        if (!name) continue;
        char *t = mira_strdup_trim(name);
        free(name);
        if (t && strcmp(t, "swaybg") == 0) {
            pid_t pid = (pid_t)atol(de->d_name);
            if (pid > 1 && pid != getpid()) kill(pid, SIGTERM);
        }
        free(t);
    }
    closedir(d);
}

int mira_reload_mango(void) {
    char *mmsg = find_in_path("mmsg");
    if (!mmsg) return -1;
    char *msg = NULL;
    int rc = spawn_wait(mmsg, "dispatch", "reload_config", NULL, NULL, &msg);
    free(msg);
    free(mmsg);
    return rc;
}

int mira_apply_wallpaper(const char *path, char **message_out) {
    if (message_out) *message_out = NULL;
    if (!path || !path[0]) {
        if (message_out) *message_out = mira_strdup("No wallpaper selected.");
        return -1;
    }
    if (!mira_is_image_path(path)) {
        if (message_out) *message_out = mira_strdup("Not a supported image file.");
        return -1;
    }
    if (!mira_path_is_regular(path)) {
        if (message_out) *message_out = mira_strdup("Wallpaper file is missing or unreadable.");
        return -1;
    }
    char *real = mira_realpath_dup(path);
    if (!real) {
        if (message_out) *message_out = mira_strdup("Could not resolve the wallpaper path.");
        return -1;
    }
    /* A static wallpaper replaces any running live wallpaper. */
    mira_live_stop();

    char *home = home_dir();
    char *tool = mira_path_join(home, ".local/bin/theme-wallpaper");
    free(home);
    int have_tool = tool && mira_path_is_executable(tool);
    const char *direct = getenv("MIRA_DIRECT_WALLPAPER");
    if (direct && strcmp(direct, "1") == 0) have_tool = 0;

    int rc = 0;
    if (have_tool) {
        char *out = NULL;
        rc = spawn_wait(tool, real, NULL, NULL, NULL, &out);
        if (rc != 0) {
            char *msg = mira_fmt("theme-wallpaper failed (%d)%s%s", rc,
                                 (out && out[0]) ? ": " : "", (out && out[0]) ? out : "");
            if (message_out) *message_out = msg; else free(msg);
        } else {
            if (message_out) *message_out = mira_strdup("Wallpaper and theme applied.");
        }
        free(out);
    } else {
        mira_stop_swaybg();
        char *swaybg = find_in_path("swaybg");
        if (!swaybg) {
            if (message_out) *message_out = mira_strdup("swaybg is not installed.");
            free(real); free(tool);
            return -1;
        }
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            int devnull = open("/dev/null", O_RDWR);
            if (devnull >= 0) {
                dup2(devnull, STDIN_FILENO);
                dup2(devnull, STDOUT_FILENO);
                dup2(devnull, STDERR_FILENO);
                if (devnull > 2) close(devnull);
            }
            char *argv[6];
            argv[0] = swaybg;
            argv[1] = mira_strdup("-i");
            argv[2] = mira_strdup(real);
            argv[3] = mira_strdup("-m");
            argv[4] = mira_strdup("fill");
            argv[5] = NULL;
            if (argv[1] && argv[2] && argv[3] && argv[4]) execv(swaybg, argv);
            _exit(127);
        } else if (pid < 0) {
            rc = -1;
            if (message_out) *message_out = mira_strdup("Could not start swaybg.");
        } else {
            if (message_out) *message_out = mira_strdup("Wallpaper applied (direct swaybg).");
        }
        free(swaybg);
    }
    free(real);
    free(tool);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Live wallpaper process tracking                                     */
/* ------------------------------------------------------------------ */

char *mira_live_pid_path(void) {
    char *dir = mira_cache_dir(); /* already the node directory, e.g. <cache>/atlas-bg */
    if (!dir) return NULL;
    char *path = mira_path_join(dir, "live.pid");
    free(dir);
    return path;
}

/* A live process is an atlas-bg instance whose command line contains --live. */
static int pid_is_live_process(pid_t pid) {
    if (pid <= 1 || pid == getpid()) return 0;
    char *path = mira_fmt("/proc/%ld/cmdline", (long)pid);
    if (!path) return 0;
    size_t len = 0;
    char *data = mira_read_small(path, 2048, &len);
    free(path);
    if (!data) return 0;
    int is_atlas = 0, is_live = 0;
    size_t off = 0;
    int first = 1;
    while (off < len) {
        const char *arg = data + off;
        size_t alen = strlen(arg);
        if (first) {
            const char *base = strrchr(arg, '/');
            base = base ? base + 1 : arg;
            if (strcmp(base, "atlas-bg") == 0 || strcmp(base, "Mira") == 0) is_atlas = 1;
            first = 0;
        } else if (strcmp(arg, "--live") == 0) {
            is_live = 1;
        }
        off += alen + 1;
    }
    free(data);
    return is_atlas && is_live;
}

static pid_t read_live_pidfile(void) {
    char *path = mira_live_pid_path();
    if (!path) return -1;
    char *data = mira_read_small(path, 64, NULL);
    free(path);
    if (!data) return -1;
    char *t = mira_strdup_trim(data);
    free(data);
    if (!t) return -1;
    pid_t pid = (pid_t)atol(t);
    free(t);
    return pid;
}

int mira_live_running(void) {
    pid_t pid = read_live_pidfile();
    if (pid > 1 && pid_is_live_process(pid)) return 1;
    /* Fallback: pidfile may be missing or stale; look for a live process. */
    DIR *d = opendir("/proc");
    if (!d) return 0;
    struct dirent *de;
    int found = 0;
    while ((de = readdir(d)) != NULL) {
        if (!isdigit((unsigned char)de->d_name[0])) continue;
        pid_t p = (pid_t)atol(de->d_name);
        if (pid_is_live_process(p)) { found = 1; break; }
    }
    closedir(d);
    return found;
}

int mira_live_stop(void) {
    pid_t pid = read_live_pidfile();
    int signalled = 0;
    if (pid > 1 && pid_is_live_process(pid)) {
        kill(pid, SIGTERM);
        signalled = 1;
    }
    /* Also stop any live process that is not tracked by the pidfile. */
    DIR *d = opendir("/proc");
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (!isdigit((unsigned char)de->d_name[0])) continue;
            pid_t p = (pid_t)atol(de->d_name);
            if (p != pid && pid_is_live_process(p)) {
                kill(p, SIGTERM);
                signalled = 1;
            }
        }
        closedir(d);
    }
    if (signalled) {
        /* Give the process a short, bounded grace period to clean up. */
        for (int i = 0; i < 25; i++) {
            if (!mira_live_running()) break;
            struct timespec ts = { 0, 20 * 1000 * 1000 };
            nanosleep(&ts, NULL);
        }
    }
    char *path = mira_live_pid_path();
    if (path) {
        unlink(path);
        free(path);
    }
    return 0;
}

char *mira_status_live_scene(void) {
    char *path = mira_state_path();
    if (!path) return NULL;
    char *data = mira_read_small(path, 64 * 1024, NULL);
    free(path);
    if (!data) return NULL;
    char *out = NULL;
    /* Only trust the scene when the recorded state is "live". */
    if (strstr(data, "\"state\":\"live\"") != NULL) {
        const char *key = "\"live_scene\":\"";
        char *p = strstr(data, key);
        if (p) {
            p += strlen(key);
            char *end = strchr(p, '"');
            if (end && end > p && (size_t)(end - p) < 32) {
                out = malloc((size_t)(end - p) + 1);
                if (out) {
                    memcpy(out, p, (size_t)(end - p));
                    out[end - p] = '\0';
                }
            }
        }
    }
    free(data);
    return out;
}

/* ------------------------------------------------------------------ */
/* Status JSON                                                         */
/* ------------------------------------------------------------------ */

void mira_json_puts(FILE *f, const char *s) {
    fputc('"', f);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            switch (*p) {
            case '"': fputs("\\\"", f); break;
            case '\\': fputs("\\\\", f); break;
            case '\n': fputs("\\n", f); break;
            case '\r': fputs("\\r", f); break;
            case '\t': fputs("\\t", f); break;
            default:
                if (*p < 0x20) fprintf(f, "\\u%04x", *p);
                else fputc(*p, f);
            }
        }
    }
    fputc('"', f);
}

int mira_status_write(const MiraStatus *st) {
    if (!st) return -1;
    char *path = mira_state_path();
    if (!path) return -1;
    char *buf = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    if (!f) {
        free(path);
        return -1;
    }
    fputs("{\"node\":\"" MIRA_NODE "\",\"contract\":", f);
    fprintf(f, "%d", MIRA_CONTRACT);
    fputs(",\"version\":\"" MIRA_VERSION "\",\"present\":", f);
    fputs(st->present ? "true" : "false", f);
    fputs(",\"pid\":", f);
    fprintf(f, "%ld", (long)getpid());
    fputs(",\"updated\":", f);
    fprintf(f, "%ld", st->updated ? st->updated : (long)time(NULL));
    fputs(",\"wallpaper\":", f);
    mira_json_puts(f, st->wallpaper ? st->wallpaper : "");
    fputs(",\"theme\":", f);
    mira_json_puts(f, st->theme ? st->theme : "");
    fputs(",\"variant\":", f);
    mira_json_puts(f, st->variant ? st->variant : "");
    fputs(",\"count\":", f);
    fprintf(f, "%llu", (unsigned long long)st->count);
    fputs(",\"view\":", f);
    mira_json_puts(f, st->view ? st->view : "home");
    fputs(",\"state\":", f);
    mira_json_puts(f, st->state ? st->state : "idle");
    fputs(",\"live_scene\":", f);
    mira_json_puts(f, st->live_scene ? st->live_scene : "");
    fputs(",\"scheme\":", f);
    mira_json_puts(f, st->scheme ? st->scheme : "auto");
    fputs(",\"last_action\":", f);
    mira_json_puts(f, st->last_action ? st->last_action : "");
    fputs("}\n", f);
    if (fclose(f) != 0) {
        free(buf);
        free(path);
        return -1;
    }
    int rc = mira_write_atomic(path, buf, len, 0644);
    free(buf);
    free(path);
    return rc;
}

int mira_status_remove(void) {
    char *path = mira_state_path();
    if (!path) return -1;
    int rc = unlink(path);
    free(path);
    return rc;
}

int mira_status_print_json(void) {
    char *path = mira_state_path();
    if (path) {
        size_t len = 0;
        char *data = mira_read_small(path, 64 * 1024, &len);
        if (data) {
            fwrite(data, 1, len, stdout);
            if (len == 0 || data[len - 1] != '\n') fputc('\n', stdout);
            free(data);
            free(path);
            return 0;
        }
        free(path);
    }
    fputs("{\"node\":\"" MIRA_NODE "\",\"contract\":", stdout);
    fprintf(stdout, "%d", MIRA_CONTRACT);
    fputs(",\"version\":\"" MIRA_VERSION "\",\"present\":false}\n", stdout);
    return 0;
}
