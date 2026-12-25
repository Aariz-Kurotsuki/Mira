#include "core/mira.h"
#include "live/live.h"
#include "ui/mira_ui.h"

#include <errno.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef MIRA_HAVE_UI
#define MIRA_HAVE_UI 1
#endif

static void print_help(void) {
    printf("Mira %s — ATLAS Background\n"
           "Usage: atlas-bg [options]\n\n"
           "  (no options)          Open the Mira live-wallpaper menu\n"
           "  --ui                  Open the Mira window explicitly\n"
           "  --live                Run the live wallpaper on the background layer\n"
           "  --scene <id>          Animation for --live / --once\n"
           "                        (tide, aurora, stars, pulse, kyoto, neon, orbit)\n"
           "  --fps <n>             Live frame rate, 1..60 (default 24)\n"
           "  --scheme <auto|mono>  Theme colours (auto) or black & white (mono)\n"
           "  --mono                Shorthand for --scheme mono\n"
           "  --scenes              List the live animation styles (use --json for JSON)\n"
           "  --once --dump <file>  Render one live frame to a PPM image and exit\n"
           "  --stop-live           Stop the live wallpaper and restore the static one\n"
           "  --apply <image>       Apply a static wallpaper (theme sync + swaybg)\n"
           "  --list                List wallpapers in the library\n"
           "  --json                Use JSON output with --list, --scenes or --status\n"
           "  --status              Print Mira's constellation status JSON\n"
           "  --reload-mango        Reload MangoWM configuration\n"
           "  --dir <path>          Override the wallpaper library root\n"
           "  --version             Print the version\n"
           "  --help                Show this help\n\n"
           "Config: ~/.config/atlas-bg/config.conf (optional)\n"
           "State:  <cache>/atlas-bg/status.json\n",
           MIRA_VERSION);
}

static int cmd_list(const char *root, int json) {
    MiraWallpaperList list;
    if (mira_scan_wallpapers(root, &list) != 0) {
        fprintf(stderr, "atlas-bg: could not scan wallpaper library\n");
        return 1;
    }
    char *active = mira_active_wallpaper();
    if (json) {
        fputs("[", stdout);
        for (size_t i = 0; i < list.count; i++) {
            const MiraWallpaper *w = &list.items[i];
            int is_active = active && strcmp(active, w->path) == 0;
            if (i) fputs(",", stdout);
            fputs("{\"path\":", stdout);
            mira_json_puts(stdout, w->path);
            fputs(",\"name\":", stdout);
            mira_json_puts(stdout, w->name);
            fputs(",\"theme\":", stdout);
            mira_json_puts(stdout, w->theme);
            fputs(",\"variant\":", stdout);
            mira_json_puts(stdout, w->variant);
            fprintf(stdout, ",\"active\":%s}", is_active ? "true" : "false");
        }
        fputs("]\n", stdout);
    } else {
        for (size_t i = 0; i < list.count; i++) {
            const MiraWallpaper *w = &list.items[i];
            int is_active = active && strcmp(active, w->path) == 0;
            printf("%c\t%s/%s\t%s\n", is_active ? '*' : ' ', w->theme, w->variant, w->path);
        }
    }
    free(active);
    mira_wallpaper_list_free(&list);
    return 0;
}

static int cmd_scenes(int json) {
    int n = mira_live_scene_count();
    if (json) {
        fputs("[", stdout);
        for (int i = 0; i < n; i++) {
            const MiraSceneInfo *s = mira_live_scene_info(i);
            if (!s) continue;
            if (i) fputs(",", stdout);
            fputs("{\"id\":", stdout);
            mira_json_puts(stdout, s->id);
            fputs(",\"name\":", stdout);
            mira_json_puts(stdout, s->name);
            fputs(",\"description\":", stdout);
            mira_json_puts(stdout, s->description);
            fputs("}", stdout);
        }
        fputs("]\n", stdout);
    } else {
        for (int i = 0; i < n; i++) {
            const MiraSceneInfo *s = mira_live_scene_info(i);
            if (!s) continue;
            printf("%-8s %-18s %s\n", s->id, s->name, s->description);
        }
    }
    return 0;
}

static void print_apply_state(const char *path, const char *state, const char *live_scene,
                              const char *last_action) {
    if (!path || !path[0]) return;
    MiraConfig cfg;
    mira_config_load(&cfg);
    char *variant = NULL;
    char *theme = mira_theme_for_path(path, cfg.wallpaper_dir, &variant);
    MiraStatus st;
    memset(&st, 0, sizeof(st));
    st.present = 0;
    st.wallpaper = path;
    st.theme = theme ? theme : "";
    st.variant = variant ? variant : "";
    st.state = state ? state : "idle";
    st.live_scene = live_scene ? live_scene : "";
    st.scheme = cfg.live_scheme ? "mono" : "auto";
    st.last_action = last_action ? last_action : "apply";
    st.updated = (long)time(NULL);
    mira_status_write(&st);
    free(theme);
    free(variant);
    mira_config_free(&cfg);
}

/* --once: render one frame of the animation to a PPM image (P6). */
static int cmd_once(int scene, const char *dump_path, int scheme) {
    if (!dump_path || !dump_path[0]) {
        fprintf(stderr, "atlas-bg: --once needs --dump <file>\n");
        return 2;
    }
    int cols = 53, rows = 20; /* 318 x 180 pixels */
    MiraGrid grid;
    if (mira_grid_init(&grid, cols, rows) != 0) {
        fprintf(stderr, "atlas-bg: out of memory\n");
        return 1;
    }
    MiraLiveColors colors;
    /* Use the active wallpaper palette when available so dumps match the theme. */
    MiraConfig cfg;
    mira_config_load(&cfg);
    char *active = mira_active_wallpaper();
    char *theme = NULL, *variant = NULL;
    MiraPalette pal;
    memset(&pal, 0, sizeof(pal));
    int have_pal = 0;
    if (active) {
        theme = mira_theme_for_path(active, cfg.wallpaper_dir, &variant);
        if (mira_palette_for(theme ? theme : "", variant ? variant : "", &pal) == 0) have_pal = 1;
    }
    mira_live_colors_for_scheme(have_pal ? &pal : NULL, scheme, &colors);
    if (have_pal) mira_palette_free(&pal);
    free(theme);
    free(variant);
    free(active);
    mira_config_free(&cfg);

    MiraLiveState st;
    mira_live_init(&st, scene, 1);
    /* Warm up ~1.3s so the frame shows the animation mid-flow. */
    for (int i = 0; i < 32; i++) mira_live_step(&st, 1.0 / 24.0);
    mira_live_draw(&st, &grid);

    int w = grid.cols * MIRA_CELL_W;
    int h = grid.rows * MIRA_CELL_H;
    size_t npix = (size_t)w * (size_t)h;
    uint32_t *px = malloc(npix * sizeof(uint32_t));
    if (!px) {
        mira_grid_free(&grid);
        fprintf(stderr, "atlas-bg: out of memory\n");
        return 1;
    }
    mira_render_full(&grid, &colors, px, w);

    int rc = 0;
    FILE *f = fopen(dump_path, "wb");
    if (!f) {
        fprintf(stderr, "atlas-bg: cannot write %s: %s\n", dump_path, strerror(errno));
        rc = 1;
    } else {
        fprintf(f, "P6\n%d %d\n255\n", w, h);
        for (size_t i = 0; i < npix; i++) {
            unsigned char rgb[3];
            rgb[0] = (unsigned char)((px[i] >> 16) & 0xff);
            rgb[1] = (unsigned char)((px[i] >> 8) & 0xff);
            rgb[2] = (unsigned char)(px[i] & 0xff);
            if (fwrite(rgb, 1, 3, f) != 3) { rc = 1; break; }
        }
        if (fclose(f) != 0) rc = 1;
        if (rc != 0) fprintf(stderr, "atlas-bg: failed writing %s\n", dump_path);
    }
    free(px);
    mira_grid_free(&grid);
    return rc;
}

static int cmd_stop_live(void) {
    int was_running = mira_live_running();
    char *active = mira_active_wallpaper();
    if (active && active[0] && mira_path_is_regular(active) && mira_is_image_path(active)) {
        char *msg = NULL;
        int rc = mira_apply_wallpaper(active, &msg);
        if (msg && msg[0]) fprintf(rc == 0 ? stdout : stderr, "%s\n", msg);
        free(msg);
        if (rc == 0) {
            print_apply_state(active, "idle", "", "stop-live");
            free(active);
            return 0;
        }
        free(active);
        return 1;
    }
    free(active);
    if (was_running) mira_live_stop();
    mira_status_remove();
    if (was_running) printf("Live wallpaper stopped.\n");
    else printf("No live wallpaper is running.\n");
    return 0;
}

int main(int argc, char **argv) {
    setlocale(LC_ALL, "");
    int want_list = 0, want_json = 0, want_ui = 0, want_status = 0, want_reload = 0;
    int want_live = 0, want_scenes = 0, want_once = 0, want_stop_live = 0;
    int fps = 0;
    const char *scene_id = NULL;
    const char *dump_path = NULL;
    const char *apply_path = NULL;
    const char *dir_override = NULL;
    int scheme_override = -1;

    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--help") == 0 || strcmp(a, "-h") == 0) {
            print_help();
            return 0;
        } else if (strcmp(a, "--version") == 0 || strcmp(a, "-v") == 0) {
            printf("Mira %s (%s)\n", MIRA_VERSION, MIRA_NODE);
            return 0;
        } else if (strcmp(a, "--list") == 0) {
            want_list = 1;
        } else if (strcmp(a, "--json") == 0) {
            want_json = 1;
        } else if (strcmp(a, "--ui") == 0) {
            want_ui = 1;
        } else if (strcmp(a, "--status") == 0) {
            want_status = 1;
        } else if (strcmp(a, "--reload-mango") == 0) {
            want_reload = 1;
        } else if (strcmp(a, "--live") == 0) {
            want_live = 1;
        } else if (strcmp(a, "--scenes") == 0) {
            want_scenes = 1;
        } else if (strcmp(a, "--once") == 0) {
            want_once = 1;
        } else if (strcmp(a, "--mono") == 0) {
            scheme_override = MIRA_LIVE_SCHEME_MONO;
        } else if (strcmp(a, "--scheme") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --scheme needs auto or mono\n");
                return 2;
            }
            const char *sv = argv[++i];
            if (strcmp(sv, "mono") == 0 || strcmp(sv, "bw") == 0 || strcmp(sv, "b&w") == 0) {
                scheme_override = MIRA_LIVE_SCHEME_MONO;
            } else if (strcmp(sv, "auto") == 0 || strcmp(sv, "theme") == 0) {
                scheme_override = MIRA_LIVE_SCHEME_AUTO;
            } else {
                fprintf(stderr, "atlas-bg: unknown scheme '%s' (use auto or mono)\n", sv);
                return 2;
            }
        } else if (strcmp(a, "--stop-live") == 0) {
            want_stop_live = 1;
        } else if (strcmp(a, "--scene") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --scene needs an id (tide, aurora, stars, pulse, kyoto, neon, orbit)\n");
                return 2;
            }
            scene_id = argv[++i];
        } else if (strcmp(a, "--fps") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --fps needs a number\n");
                return 2;
            }
            fps = atoi(argv[++i]);
        } else if (strcmp(a, "--dump") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --dump needs a file path\n");
                return 2;
            }
            dump_path = argv[++i];
        } else if (strcmp(a, "--apply") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --apply needs a path\n");
                return 2;
            }
            apply_path = argv[++i];
        } else if (strcmp(a, "--dir") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "atlas-bg: --dir needs a path\n");
                return 2;
            }
            dir_override = argv[++i];
        } else {
            fprintf(stderr, "atlas-bg: unknown option %s (try --help)\n", a);
            return 2;
        }
    }

    if (want_status) {
        return mira_status_print_json();
    }
    if (want_scenes) {
        return cmd_scenes(want_json);
    }
    if (want_reload) {
        int rc = mira_reload_mango();
        if (rc != 0) {
            fprintf(stderr, "atlas-bg: reload failed (mmsg unavailable?)\n");
            return 1;
        }
        return 0;
    }
    if (want_stop_live) {
        return cmd_stop_live();
    }
    if (want_once || want_live) {
        int idx = scene_id ? mira_live_scene_index(scene_id) : 0;
        if (idx < 0) {
            fprintf(stderr, "atlas-bg: unknown scene '%s' (try --scenes)\n", scene_id ? scene_id : "");
            return 2;
        }
        int scheme = scheme_override;
        if (scheme < 0) {
            MiraConfig scfg;
            mira_config_load(&scfg);
            scheme = scfg.live_scheme ? MIRA_LIVE_SCHEME_MONO : MIRA_LIVE_SCHEME_AUTO;
            mira_config_free(&scfg);
        }
        if (want_once) return cmd_once(idx, dump_path, scheme);
        return mira_live_wayland_run(idx, fps, scheme);
    }
    if (apply_path) {
        char *msg = NULL;
        int rc = mira_apply_wallpaper(apply_path, &msg);
        if (msg && msg[0]) {
            fprintf(rc == 0 ? stdout : stderr, "%s\n", msg);
        }
        free(msg);
        if (rc == 0) print_apply_state(apply_path, "idle", "", "apply");
        return rc == 0 ? 0 : 1;
    }
    if (want_list) {
        MiraConfig cfg;
        mira_config_load(&cfg);
        const char *root = dir_override ? dir_override : cfg.wallpaper_dir;
        int rc = cmd_list(root, want_json);
        mira_config_free(&cfg);
        return rc;
    }
    if (want_json) {
        return mira_status_print_json();
    }

    if (want_ui || argc == 1) {
        MiraConfig cfg;
        mira_config_load(&cfg);
        if (dir_override) {
            free(cfg.wallpaper_dir);
            cfg.wallpaper_dir = mira_strdup(dir_override);
        }
        if (!want_ui && !getenv("WAYLAND_DISPLAY") && !getenv("DISPLAY")) {
            fprintf(stderr, "atlas-bg: no Wayland/X11 display; use --live, --list, --apply or --status\n");
            mira_config_free(&cfg);
            return 1;
        }
#if MIRA_HAVE_UI
        int rc = mira_ui_run(&cfg);
#else
        fprintf(stderr, "atlas-bg: built without GTK3; the UI is unavailable\n");
        int rc = 1;
#endif
        mira_config_free(&cfg);
        return rc;
    }
    print_help();
    return 0;
}
