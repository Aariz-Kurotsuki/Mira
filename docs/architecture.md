# Mira architecture

Mira (`atlas-bg`) is split into three small layers that never block each other:

| Layer | Files | Responsibility |
| --- | --- | --- |
| Core | `src/core/mira.[ch]` | Paths, atomic file I/O, wallpaper library scan, palette parsing, config, static apply, live-process tracking, status JSON. POSIX + libc only. Small-file reads also handle size-0 pseudo-files such as `/proc/<pid>/cmdline` with a bounded read. |
| Live engine | `src/live/*` | Glyph font, seven animation scenes, cell grid, tile renderer, Wayland layer-shell background client. libc + libm + wayland-client only. |
| UI | `src/ui/mira_ui.c` | GTK3 animation picker with live previews + static wallpaper gallery. Falls back to `mira_ui_stub.c` when GTK3 is unavailable at build time. |

## Live pipeline

1. `mira_live_colors_for_scheme` picks the 16-entry ramp: `auto` resolves the active
   wallpaper's theme colours, `mono` builds a linear black-to-white grayscale ramp and
   ignores the palette. `mira_live_draw` fills a `MiraGrid` (`cols x rows` cells of `ch` +
   ramp index) using normalized scene coordinates, so the 48x18 preview card and the
   fullscreen output show the same scene in either scheme.
2. `mira_render_dirty` compares `cur` and `prev` cell by cell, blits only changed 6x9 tiles
   from a pre-built tile cache (glyph x palette colour), and returns horizontal damage runs.
3. The Wayland runner draws on the `background` layer of `wlr-layer-shell` with an empty input
   region, double-buffered `wl_shm` buffers, and `wl_surface.frame` pacing. When the compositor
   stops sending frame callbacks (hidden workspace, locked screen, no outputs), nothing is
   rendered or committed, so CPU use drops to zero.

## Processes and state

* The UI never renders the fullscreen animation. "Apply live" stops `swaybg` and any previous
  live process, spawns `atlas-bg --live --scene <id> --fps 24 --scheme auto|mono` detached,
  and waits briefly for `<cache>/atlas-bg/live.pid` to point at a live process.
* Applying a static wallpaper calls `mira_live_stop()` first, then the existing
  `~/.local/bin/theme-wallpaper` helper (or `swaybg` directly as fallback).
* "Stop live" sends SIGTERM to the tracked live process and restores the last static wallpaper
  when one is recorded; without a static wallpaper it just stops live and removes status.
* Live processes are verified through `/proc/<pid>/cmdline` (`atlas-bg` + `--live`) before any
  signal is sent, and stale pidfiles are ignored. The pidfile lives directly in the node cache
  directory next to `status.json` (`<cache>/atlas-bg/live.pid`).
* Palette: the live process resolves the active wallpaper's theme from `themes.conf`, or uses
  the grayscale `mono` ramp, and builds a 16-colour ramp; the UI re-reads the palette after
  each static apply and re-renders previews. The Home header's *Theme colours* / *Black & white*
  toggle saves `live_scheme`, updates previews immediately, and restarts a running live scene
  with the new scheme. Previews convert the renderer's `0xFFRRGGBB` pixels to RGBA bytes for
  GdkPixbuf.

## Failure behaviour

* No Wayland display or no `wlr-layer-shell`: the live process prints a one-line error and exits;
  the UI reports it in the status bar and leaves the wallpaper untouched.
* Missing/corrupt `themes.conf`, status JSON, pidfile or config: defaults are used.
* `SIGINT`/`SIGTERM`/`SIGHUP` and compositor disconnects shut the live process down cleanly and
  remove only its own pidfile.

## Tests

* `tests/test_core.c` — paths, atomic I/O (including size-0 `/proc` pseudo-files), scanning,
  palette parsing, config and `live_scheme` persistence, apply validation, status JSON, live
  pidfile handling.
* `tests/test_live.c` — scene determinism, glyph coverage, colour bounds, auto/mono scheme
  ramps (mono grayscale output for every scene), renderer pixel output and
  incremental-vs-full rendering equality.
