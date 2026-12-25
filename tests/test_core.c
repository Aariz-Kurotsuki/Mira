#include "core/mira.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int failures = 0;
static int checks = 0;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } \
} while (0)

static void write_file(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "cannot write %s: %s\n", path, strerror(errno)); exit(2); }
    fputs(data, f);
    fclose(f);
}

static void touch_image(const char *path) {
    write_file(path, "not-a-real-image");
}

int main(void) {
    char tmpl[] = "/tmp/mira-test-XXXXXX";
    char *tmp = mkdtemp(tmpl);
    CHECK(tmp != NULL);
    if (!tmp) return 1;

    char *home = mira_path_join(tmp, "home");
    char *cache = mira_path_join(tmp, "cache");
    char *mira_cache = mira_path_join(tmp, "mira-cache");
    CHECK(home && cache && mira_cache);
    CHECK(mira_mkdir_p(home, 0700) == 0);
    CHECK(mira_mkdir_p(cache, 0700) == 0);
    setenv("HOME", home, 1);
    setenv("XDG_CACHE_HOME", cache, 1);
    setenv("MIRA_CACHE_DIR", mira_cache, 1);
    unsetenv("ATLAS_CACHE_DIR");
    unsetenv("XDG_CONFIG_HOME");

    /* Strings and path helpers */
    char *t = mira_strdup_trim("  hello \t ");
    CHECK(t && strcmp(t, "hello") == 0);
    free(t);
    char *lo = mira_strdup_lower("DrAcUlA");
    CHECK(lo && strcmp(lo, "dracula") == 0);
    free(lo);
    char *j = mira_path_join("/a/b/", "c");
    CHECK(j && strcmp(j, "/a/b/c") == 0);
    free(j);
    j = mira_path_join("/a/b", "c");
    CHECK(j && strcmp(j, "/a/b/c") == 0);
    free(j);
    CHECK(mira_is_image_path("x.PNG") == 1);
    CHECK(mira_is_image_path("x.jpeg") == 1);
    CHECK(mira_is_image_path("x.txt") == 0);
    CHECK(mira_is_image_path("noext") == 0);
    CHECK(mira_path_is_regular(tmp) == 0);

    /* Atomic write + read */
    char *nested = mira_path_join(tmp, "deep/dir/state.json");
    CHECK(nested && mira_write_atomic(nested, "abc\n", 4, 0644) == 0);
    size_t len = 0;
    char *read = mira_read_small(nested, 1024, &len);
    CHECK(read && len == 4 && strcmp(read, "abc\n") == 0);
    free(read);
    CHECK(mira_read_small(nested, 2, NULL) == NULL);

    /* Scan library */
    char *lib = mira_path_join(tmp, "Wallpapers");
    char *d1 = mira_path_join(lib, "Dracula/Dark");
    char *d2 = mira_path_join(lib, "Nord/Light");
    char *d3 = mira_path_join(lib, "Nord/Dark");
    CHECK(mira_mkdir_p(d1, 0700) == 0);
    CHECK(mira_mkdir_p(d2, 0700) == 0);
    CHECK(mira_mkdir_p(d3, 0700) == 0);
    char *p1 = mira_path_join(d1, "beta.png");
    char *p2 = mira_path_join(d2, "alpha.jpg");
    char *p3 = mira_path_join(d3, "gamma.webp");
    char *p4 = mira_path_join(d3, "ignore.txt");
    char *p5 = mira_path_join(d3, ".hidden.png");
    char *p6 = mira_path_join(d1, "dir.png");
    CHECK(mira_mkdir_p(p6, 0700) == 0);
    touch_image(p1); touch_image(p2); touch_image(p3); write_file(p4, "x");
    touch_image(p5);
    MiraWallpaperList list;
    CHECK(mira_scan_wallpapers(lib, &list) == 0);
    CHECK(list.count == 3);
    if (list.count == 3) {
        CHECK(strcmp(list.items[0].theme, "dracula") == 0);
        CHECK(strcmp(list.items[0].variant, "dark") == 0);
        CHECK(strcmp(list.items[0].name, "beta.png") == 0);
        CHECK(strcmp(list.items[1].theme, "nord") == 0);
        CHECK(strcmp(list.items[1].variant, "dark") == 0);
        CHECK(strcmp(list.items[2].name, "alpha.jpg") == 0);
    }
    const MiraWallpaper *found = mira_find_by_path(&list, p3);
    CHECK(found != NULL && strcmp(found->name, "gamma.webp") == 0);
    CHECK(mira_find_by_path(&list, "/does/not/exist.png") == NULL);

    /* Theme derivation */
    char *variant = NULL;
    char *theme = mira_theme_for_path(p1, lib, &variant);
    CHECK(theme && strcmp(theme, "dracula") == 0);
    CHECK(variant && strcmp(variant, "dark") == 0);
    free(theme); free(variant);
    theme = mira_theme_for_path("/odd/place/x.png", lib, &variant);
    CHECK(theme && strcmp(theme, "") == 0);
    CHECK(variant && strcmp(variant, "") == 0);
    free(theme); free(variant);
    theme = mira_theme_for_path("/home/u/Pictures/Wallpapers/Rose-Pine/Dark/x.png", "/other", &variant);
    CHECK(theme && strcmp(theme, "rose-pine") == 0);
    CHECK(variant && strcmp(variant, "dark") == 0);
    free(theme); free(variant);

    /* Empty/missing library degrades to zero items */
    MiraWallpaperList empty;
    CHECK(mira_scan_wallpapers("/nonexistent-mira-root", &empty) == 0);
    CHECK(empty.count == 0);
    mira_wallpaper_list_free(&empty);

    /* Active wallpaper resolution */
    CHECK(mira_active_wallpaper() == NULL);
    char *mango_theme_dir = mira_path_join(cache, "mango-theme");
    CHECK(mira_mkdir_p(mango_theme_dir, 0700) == 0);
    char *active_file = mira_path_join(mango_theme_dir, "wallpaper");
    char *p1_real = realpath(p1, NULL);
    CHECK(p1_real != NULL);
    if (p1_real) {
        char *line = mira_fmt("  %s \n", p1_real);
        write_file(active_file, line);
        free(line);
        char *active = mira_active_wallpaper();
        CHECK(active && strcmp(active, p1_real) == 0);
        free(active);
    }
    write_file(active_file, "/missing/file.png\n");
    CHECK(mira_active_wallpaper() == NULL);
    free(p1_real);

    /* Palette parsing from themes.conf */
    char *mango_cfg = mira_path_join(home, ".config-mango/mango");
    CHECK(mira_mkdir_p(mango_cfg, 0700) == 0);
    char *themes = mira_path_join(mango_cfg, "themes.conf");
    write_file(themes,
        "# comment\n"
        "[dracula.dark]\n"
        "background=\"#282a36\"; surface=\"#21222c\"; foreground=\"#f8f8f2\"\n"
        "accent=\"#bd93f9\"; accent_fg=\"#282a36\"; bad=\"notacolor\"\n"
        "[nord.light]\n"
        "background=\"#eceff4\"; foreground=\"#2e3440\"; accent=\"#5e81ac\"\n");
    MiraPalette pal;
    CHECK(mira_palette_for("Dracula", "Dark", &pal) == 0);
    CHECK(pal.background && strcmp(pal.background, "#282a36") == 0);
    CHECK(pal.accent && strcmp(pal.accent, "#bd93f9") == 0);
    CHECK(pal.foreground && strcmp(pal.foreground, "#f8f8f2") == 0);
    CHECK(mira_palette_is_light(&pal) == 0);
    CHECK(pal.red && pal.red[0] == '#');
    mira_palette_free(&pal);
    CHECK(mira_palette_for("nord", "light", &pal) == 0);
    CHECK(mira_palette_is_light(&pal) == 1);
    CHECK(strcmp(pal.background, "#eceff4") == 0);
    mira_palette_free(&pal);
    CHECK(mira_palette_for("unknown", "dark", &pal) == -1);
    CHECK(pal.background && pal.background[0] == '#');
    mira_palette_free(&pal);
    CHECK(mira_palette_for(NULL, NULL, &pal) == -1);
    mira_palette_free(&pal);

    /* Config */
    MiraConfig cfg;
    mira_config_load(&cfg);
    CHECK(cfg.show_launchers == 1);
    CHECK(cfg.wallpaper_dir != NULL);
    mira_config_free(&cfg);
    char *cfgdir = mira_path_join(tmp, "cfgdir");
    CHECK(mira_mkdir_p(cfgdir, 0700) == 0);
    setenv("MIRA_CONFIG_DIR", cfgdir, 1);
    char *cfgpath = mira_path_join(cfgdir, "config.conf");
    write_file(cfgpath,
        "# mira settings\n"
        "wallpaper_dir=/tmp/pics\n"
        "launcher=off\n"
        "width=900\n"
        "height=notanumber\n"
        "mystery_key=whatever\n"
        "width=99999\n");
    mira_config_load(&cfg);
    CHECK(cfg.wallpaper_dir && strcmp(cfg.wallpaper_dir, "/tmp/pics") == 0);
    CHECK(cfg.show_launchers == 0);
    CHECK(cfg.window_width == 900);
    CHECK(cfg.window_height == 680);
    CHECK(cfg.live_scheme == 0);
    mira_config_free(&cfg);

    /* Live colour scheme config + persistence */
    write_file(cfgpath, "wallpaper_dir=/tmp/pics\nlive_scheme = mono\nwidth=880\n");
    mira_config_load(&cfg);
    CHECK(cfg.live_scheme == 1);
    CHECK(cfg.window_width == 880);
    mira_config_free(&cfg);
    CHECK(mira_config_set_live_scheme(0) == 0);
    mira_config_load(&cfg);
    CHECK(cfg.live_scheme == 0);
    CHECK(cfg.wallpaper_dir && strcmp(cfg.wallpaper_dir, "/tmp/pics") == 0);
    CHECK(cfg.window_width == 880);
    mira_config_free(&cfg);
    CHECK(mira_config_set_live_scheme(1) == 0);
    mira_config_load(&cfg);
    CHECK(cfg.live_scheme == 1);
    CHECK(cfg.wallpaper_dir && strcmp(cfg.wallpaper_dir, "/tmp/pics") == 0);
    mira_config_free(&cfg);
    char *saved = mira_read_small(cfgpath, 64 * 1024, NULL);
    CHECK(saved != NULL);
    if (saved) {
        CHECK(strstr(saved, "live_scheme = mono") != NULL);
        CHECK(strstr(saved, "wallpaper_dir=/tmp/pics") != NULL);
    }
    free(saved);
    CHECK(mira_config_set_live_scheme(2) == 0); /* anything non-zero means mono */
    mira_config_load(&cfg);
    CHECK(cfg.live_scheme == 1);
    mira_config_free(&cfg);
    CHECK(mira_config_set_live_scheme(0) == 0);

    /* Apply validation */
    char *msg = NULL;
    CHECK(mira_apply_wallpaper(NULL, &msg) != 0);
    CHECK(msg && msg[0]);
    free(msg); msg = NULL;
    CHECK(mira_apply_wallpaper(p4, &msg) != 0);
    CHECK(msg && msg[0]);
    free(msg); msg = NULL;
    char *missing = mira_path_join(tmp, "missing.png");
    CHECK(mira_apply_wallpaper(missing, &msg) != 0);
    CHECK(msg && msg[0]);
    free(msg); msg = NULL;

    /* Status JSON atomic write with escaping */
    MiraStatus st;
    memset(&st, 0, sizeof(st));
    st.present = 1;
    st.wallpaper = "a\"b\\c\n.png";
    st.theme = "dracula";
    st.variant = "dark";
    st.count = 3;
    st.view = "wallpapers";
    st.state = "idle";
    st.last_action = "apply";
    st.updated = 1700000000;
    CHECK(mira_status_write(&st) == 0);
    char *sp = mira_state_path();
    CHECK(sp && strstr(sp, "mira-cache") != NULL);
    size_t slen = 0;
    char *sjson = mira_read_small(sp, 4096, &slen);
    CHECK(sjson != NULL);
    if (sjson) {
        CHECK(strstr(sjson, "\"node\":\"atlas-bg\"") != NULL);
        CHECK(strstr(sjson, "\"contract\":1") != NULL);
        CHECK(strstr(sjson, "\"present\":true") != NULL);
        CHECK(strstr(sjson, "\"count\":3") != NULL);
        CHECK(strstr(sjson, "\"wallpaper\":\"a\\\"b\\\\c\\n.png\"") != NULL);
    }
    free(sjson);
    free(sp);
    CHECK(mira_status_remove() == 0);
    CHECK(mira_status_remove() != 0);
    CHECK(mira_status_write(NULL) != 0);

    /* Pseudo-files such as /proc/<pid>/cmdline report st_size 0 but must be readable. */
    size_t plen = 0;
    char *pcmd = mira_read_small("/proc/self/cmdline", 2048, &plen);
    CHECK(pcmd != NULL);
    CHECK(plen > 0);
    CHECK(pcmd && strstr(pcmd, "test_core") != NULL);
    free(pcmd);
    char *pcomm = mira_read_small("/proc/self/comm", 64, NULL);
    CHECK(pcomm != NULL && pcomm[0] != '\0');
    free(pcomm);
    CHECK(mira_read_small("/proc/self/cmdline", 1, &plen) == NULL || plen <= 1);

    /* Live pidfile lives next to status.json (node dir, no extra nesting). */
    char *pidp = mira_live_pid_path();
    char *statedir = mira_path_join(mira_cache, "status.json");
    CHECK(pidp != NULL);
    CHECK(pidp && strcmp(pidp, "") != 0);
    if (pidp && sp) {
        CHECK(strstr(pidp, "/atlas-bg/atlas-bg/") == NULL);
        CHECK(strncmp(pidp, mira_cache, strlen(mira_cache)) == 0);
        CHECK(strcmp(pidp + strlen(pidp) - 9, "/live.pid") == 0);
    }
    if (pidp && sp) {
        char *statenow = mira_state_path();
        CHECK(statenow && strncmp(pidp, statenow, strlen(statenow) - strlen("/status.json")) == 0);
        free(statenow);
    }
    CHECK(mira_live_running() == 0);
    CHECK(mira_live_stop() == 0);
    free(pidp);
    free(statedir);

    free(nested); free(cfgpath); free(cfgdir);
    free(mango_theme_dir); free(active_file); free(themes); free(mango_cfg);
    free(lib); free(d1); free(d2); free(d3); free(p1); free(p2); free(p3);
    free(p4); free(p5); free(p6); free(missing);
    mira_wallpaper_list_free(&list);
    free(home); free(cache); free(mira_cache);

    printf("%d checks, %d failures\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
