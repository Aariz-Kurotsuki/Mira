# Mira architecture

Mira (`atlas-bg`) is split into three small layers that never block each other:

| Layer | Files | Responsibility |
| --- | --- | --- |
| Core | `src/core/mira.[ch]` | Paths, atomic file I/O, wallpaper library scan, palette parsing, config, static apply, live-process tracking, status JSON. POSIX + libc only. Small-file reads also handle size-0 pseudo-files such as `/proc/<pid>/cmdline` with a bounded read. |
| Live engine | `src/live/*` | Glyph font, seven animation scenes, cell grid, tile renderer, Wayland layer-shell background client. libc + libm + wayland-client only. |
| UI | `src/ui/mira_ui.c` | GTK3 window: live-wallpaper picker (animated hero preview + seven preview cards) and static wallpaper gallery. Falls back to `mira_ui_stub.c` when GTK3 is unavailable at build time. |

## Live pipeline

1. `mira_live_colors_for_scheme` picks the 16-entry ramp: `auto` resolves the active wallpaper's theme colours, `mono` builds a linear
   black-to-white grayscale ramp and ignores the palette. `mira_live_draw` fills a `MiraGrid` (`cols x rows` cells of `ch` + ramp index)
   using normalized scene coordinates, so the 40x15 hero preview, the 48x18 preview card and the fullscreen output show the same scene
   in either scheme. Each scene keeps a lazily built, size-keyed cache (trig tables, hash grid, and static base art for
   `kyoto`/`neon`/`orbit`).
2. `mira_render_dirty` compares `cur` and `prev` cell by cell, blits only changed 6x9 tiles from a pre-built tile cache (glyph x palette
   colour), and returns horizontal damage runs.
3. The Wayland runner draws on the `background` layer of `wlr-layer-shell` (namespace `atlas-bg-live`, no keyboard interactivity) with
   an empty input region, double-buffered `wl_shm` buffers, and `wl_surface.frame` pacing. When the compositor stops sending frame
   callbacks (hidden workspace, locked screen, no outputs), nothing is rendered or committed, so CPU use drops to zero.

## Palette

* The ramp has 16 entries (`MIRA_LIVE_MAX_COLORS`): `colors[0]` is the cell background, `1..15` are glyph colours, and a cell with `ch == 0`, `ch == ' '` or `fg == 0` is empty.
* `auto` (`mira_live_colors_from_palette`): the theme `background` is ignored (`(void)bg`). Entry **0 is always `0x000000` true black**;
  entries 1 and 2 are deep blue shadow tiers (black mixed with theme `blue` at **26 %** and **50 %**); 3..11 are the raw theme colours
  (`fg, accent, cyan, blue, magenta, yellow, green, orange, red`, with built-in defaults); 12..14 mix accent/cyan/magenta 40-45 % toward
  white; 15 is `0xf5f7fa`.
* `mono` (`mira_live_colors_for_scheme` -> `mira_live_colors_mono(0, 0)`): pure grayscale, palette ignored, **background lightness 0**
  (`0x000000`) and 15 linear steps to `0xffffff`. Custom tints are clamped (background luma <= 28, foreground >= 232).
* The renderer (`src/live/render.c`) emits opaque `0xFFRRGGBB` pixels (XRGB8888, alpha 0xFF); previews convert each pixel to RGBA bytes
  (R, G, B, 0xFF) for `GdkPixbuf`.

## UI architecture

* **Window**: default 1120x680 (config `width`/`height`), minimum 760x460, undecorated. Layout: 208 px sidebar (gradient brand mark,
  `Live wallpapers` / `Wallpapers` nav, version/hint footer) and a main column (header with theme chip, search entry and close button; a
  `GtkStack` with `home` and `wallpapers`; status bar).
* **Palette-driven CSS**: `app_apply_css` composes one CSS string from the Mango palette (surface tiers, `fg`, `muted`, `outline`,
  `accent`, `accent_fg`) with gradients for the brand mark, active nav item, chips, buttons and the scheme toggle, then loads it via
  `GtkCssProvider`. No stylesheet files ship with the app.
* **Home ("Live wallpapers")**: eyebrow/title/subtitle, a hero "now showing" panel (240x135 preview, chip, title, meta, "Open gallery" +
  "Stop live"), the "ANIMATION STYLES" header with a scene-count chip and the `Theme colours` / `Black & white` segmented toggle, a
  2-column grid of the 7 live preview cards, "QUICK ACTIONS" (Re-apply theme, Wallpapers folder, Reload Mango) and a hint line.
* **Hero live preview**: while a live scene runs, `app_live_preview_ensure` gives the hero its own `MiraGrid` (40x15 cells = 240x135 px)
  and `MiraLiveState` (seeded `7 + scene`, warmed 26 steps); the 250 ms preview timer steps and re-renders it. When idle, grid, pixels
  and pixbuf are freed (`app_live_preview_free`) and the hero shows the active wallpaper's static thumbnail.
* **Live cards**: each of the 7 cards owns a 48x18-cell grid (= 288x162 px), a `MiraLiveState` and a pixbuf; it is rendered once before
  the window is shown, then stepped every 250 ms (`PREVIEW_INTERVAL_MS`) with monotonic `dt` clamped to 0.25 s. The timer skips work
  unless the view is `home` and the window is mapped. The running card shows an `ACTIVE` badge and "Running now".
* **Wallpapers view**: eyebrow, title + "N in library" chip, theme filter pills (`All` + themes in the library), and a flow box (2-3 per
  row) of cards with 240x135 thumbnails, an `ACTIVE` badge for the applied static wallpaper and middle-ellipsized filenames. Thumbnails
  are cached as PNG in `<cache>/atlas-bg/thumbs` (keyed by path hash, mtime, size) and produced by one worker thread (`GThreadPool`, max
  1 thread) on first opening the view.
* **Scheme toggle**: `set_scheme` saves `live_scheme` via `mira_config_set_live_scheme`, rebuilds the ramp, re-renders cards and hero at
  once, and restarts a running live scene with the new `--scheme` (or notes it will apply after the current change if one is in flight).
* **Initial view**: `MIRA_VIEW=wallpapers` is read *after* `gtk_widget_show_all`, because GTK3 does not honour
  `gtk_stack_set_visible_child_name` on an unrealized stack; badges and the now-panel are refreshed after `show_all` too, since it
  reveals hidden children.
* **Shortcuts / cleanup**: `Ctrl+F` opens the gallery and focuses search; `Esc` clears focused search, else closes the window. On
  destroy the preview timer is removed, the thumbnail pool drained, and `status.json` kept only if a live scene is running. After
  `gtk_main` the timer, pool, CSS provider, hero grid/pixbuf/pixels, cards, pills, list, palette, config and strings are released.

## Processes and state

```
Mira UI (GTK3) --"Apply live"--> detached: atlas-bg --live --scene <id> --fps 24 --scheme auto|mono
   | polls <cache>/atlas-bg/live.pid (<= 80 x 25 ms)   | writes / removes live.pid
   | writes status.json (view, state, last_action)     | writes status.json (state "live", live_scene, scheme)
   v                                                   v
<cache>/atlas-bg/status.json <------------------- wlr-layer-shell "background" layer (wl_shm x2, frame paced)
```

* The UI never renders the fullscreen animation. Work items (static apply, live apply, stop live) run on a short-lived worker thread and
  return via `g_idle_add`; while one is in flight the state is `applying` and further requests are refused with a status message.
* "Apply live" stops the previous live process and `swaybg`, spawns `atlas-bg --live --scene <id> --fps 24 --scheme auto|mono` detached,
  and waits briefly for `<cache>/atlas-bg/live.pid` to point at a live process. Re-clicking the running scene only prints a status
  message.
* Applying a static wallpaper calls `mira_live_stop()` first, then `~/.local/bin/theme-wallpaper` (or `swaybg` directly as fallback);
  the UI reloads palette/theme and re-renders previews. "Stop live" sends SIGTERM and restores the last static wallpaper when one is
  recorded, else just stops live and removes status.
* Live processes are verified through `/proc/<pid>/cmdline` (`atlas-bg` + `--live`) before any signal is sent, and stale pidfiles are
  ignored. The pidfile lives next to `status.json` (`<cache>/atlas-bg/live.pid`).
* Config keys (`~/.config/atlas-bg/config.conf`, `XDG_CONFIG_HOME` aware): `wallpaper_dir`, `launcher`, `width`, `height`,
  `live_scheme`; unknown keys are ignored and defaults fill gaps.

## Failure behaviour

* No Wayland display or no `wlr-layer-shell`: the live process prints a one-line error and exits; the UI reports it in the status bar
  and leaves the wallpaper untouched. KWin (KDE Plasma) and Mutter (GNOME) do not expose `wlr-layer-shell`, so live scenes cannot run
  there; Sway, Hyprland and other wlroots compositors are supported. The GTK3 window itself still opens and renders previews on any
  desktop with GTK3.
* Static apply backends are limited to `~/.local/bin/theme-wallpaper` and the `swaybg` fallback, so applying a static wallpaper only
  works on Mango and layer-shell compositors with `swaybg`; KDE Plasma and GNOME have no backend and applying reports an error. No
  Plasma/GNOME integration is planned.
* Without Mango (`themes.conf`, `mmsg`, the mango-theme wallpaper pointer), the palette falls back to built-in defaults, `--reload-mango`
  is unavailable, and the stored theme/path is used only for display; config and state stay on XDG paths.
* Missing/corrupt `themes.conf`, status JSON, pidfile or config: defaults are used.
* `SIGINT`/`SIGTERM`/`SIGHUP` and compositor disconnects shut the live process down cleanly and remove only its own pidfile. Without
  GTK3 at build time the UI stub reports the window as unavailable; without `wayland-client` live wallpapers report as unavailable.

## Tests

`make test` builds and runs both standalone suites (no display or compositor needed):

* `tests/test_core.c` — 109 checks: paths, atomic I/O (including size-0 `/proc` pseudo-files), scanning, palette parsing, config and
  `live_scheme` persistence, apply validation, status JSON, live pidfile handling.
* `tests/test_live.c` — 2031 checks: the 7 scene ids, order and names, glyph coverage, 16-entry ramps (entry 0 is `0x000000` for the
  default ramp, any custom palette and mono; mono is grayscale for every scene), shooting-star state, scene output at 40x15 and 120x40,
  determinism over time and seeds, renderer pixels (alpha `0xFF`, background preserved) and incremental-vs-full equality.
