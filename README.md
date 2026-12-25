# Mira — ATLAS Background

Mira (`atlas-bg`) is a light, fast and safe wallpaper manager for the ATLAS desktop:
a static wallpaper gallery plus a menu of **live animation styles** drawn as original
glyph art on the Wayland background layer.

No video files, no GPU pipeline, no daemons and no polling. The live engine is a small
Wayland layer-shell client (libc + libm + wayland-client); the UI is GTK3 and stays
fully usable without the live engine.

## Features

* **Live wallpapers** — seven from-scratch ASCII/glyph scenes, colour-matched to
  the active Mango theme:
  * `tide` — *Glyph Tide*: a drifting two-tone ASCII wave field
  * `aurora` — *Aurora Curtains*: drifting ribbons of glyph light
  * `stars` — *Star Drift*: parallax stars and shooting stars
  * `pulse` — *Ripple Pulse*: slow rings echoing from the center
  * `kyoto` — *Torii Dusk*: a vermilion shrine gate, layered mountains, moonlit
    water reflections, drifting clouds and falling petals
  * `neon` — *Neon Rain*: a detailed three-depth city skyline with lit windows,
    neon signs, rooftop beacons, slanted rain and wet-water reflections
  * `orbit` — *Ringed Giant*: a banded gas giant with tilted rings, ring gaps,
    a moving storm oval and a small orbiting moon
* **Animation picker** — the Home screen shows every style as an animated preview card
  at 48x18 cells. Click a card to apply it live; "Stop live" restores the static wallpaper.
* **Black & white mode** — toggle *Black & white* in the Home header (or pass
  `--scheme mono` / `--mono`) for a pure grayscale ramp that ignores the theme palette;
  previews, the live wallpaper and the saved preference switch together.
* **Static wallpaper gallery** — searches `~/Pictures/Wallpapers`, filters by theme,
  caches 240x135 thumbnails and applies through `~/.local/bin/theme-wallpaper` so the
  Mango theme and palette stay in sync.
* **Theme sync** — reads Mango's `themes.conf` palette for the UI and the live scenes.
* **Safe by design** — guarded reads, atomic writes, stale pidfiles ignored, processes
  verified through `/proc` before signalling, graceful failure when the compositor has
  no `wlr-layer-shell`.

## Usage

```sh
atlas-bg                       # open the live-wallpaper menu + gallery
atlas-bg --live --scene tide   # run a live wallpaper directly (foreground)
atlas-bg --live --scene aurora --fps 30
atlas-bg --live --scene tide --scheme mono     # black & white live scene
atlas-bg --live --scene tide --mono            # shorthand for --scheme mono
atlas-bg --scenes              # list animation styles (--json for JSON)
atlas-bg --once --scene stars --dump frame.ppm   # render one frame to a PPM
atlas-bg --stop-live           # stop live, restore the static wallpaper
atlas-bg --apply ~/Pictures/Wallpapers/Nord/Dark/foo.png
atlas-bg --list [--json]       # list the wallpaper library
atlas-bg --status              # print constellation status JSON
atlas-bg --reload-mango        # mmsg dispatch reload_config
atlas-bg --version | --help
```

In the window: **Ctrl+F** jumps to gallery search, **Esc** closes; the sidebar switches
between *Live wallpapers* and *Wallpapers*.

## Configuration (optional)

`~/.config/atlas-bg/config.conf` (`XDG_CONFIG_HOME` aware):

```ini
wallpaper_dir = /home/me/Pictures/Wallpapers
width = 1120
height = 680
live_scheme = auto             # auto (theme palette) or mono (black & white)
```

Unknown keys are ignored; missing or unreadable config uses defaults. The live frame
rate defaults to 24 fps and is clamped to 1..60 (`--fps`). The Home screen scheme toggle
saves `live_scheme`; `--scheme auto|mono` (or `--mono`) overrides it for direct runs.

## Build

Dependencies: a C99 compiler, `make`, `pkg-config`; GTK3 for the UI; `wayland-client`
and `wayland-scanner` for live wallpapers (the vendored
`protocol/wlr-layer-shell-unstable-v1.xml` and `protocol/xdg-shell.xml` are compiled
into the binary). Without wayland-client the build falls back to a stub and live
wallpapers report as unavailable.

```sh
make            # builds ./atlas-bg
make test       # runs tests/test_core and tests/test_live
make install    # PREFIX=/usr/local by default
```

## Integration

Mira is a node in the ATLAS constellation (contract v1) under the node id `atlas-bg`.

**Publishes:** `<cache>/atlas-bg/status.json` (`ATLAS_CACHE_DIR`, else
`XDG_CACHE_HOME`, else `~/.cache`; Mango sessions use `~/.cache-mango`), written
atomically by the UI and by the live process:

```json
{"node":"atlas-bg","contract":1,"version":"0.1.0","present":true,"pid":1234,
 "updated":1798224447,"wallpaper":"/home/me/Pictures/Wallpapers/Dracula/Dark/minimal-kraken.png",
 "theme":"dracula","variant":"dark","count":103,"view":"home","state":"live",
 "live_scene":"tide","scheme":"auto","last_action":"live"}
```

`state` is `live` while a live scene runs, `applying` during a wallpaper change and
`idle` otherwise; `live_scene` names the active animation (empty when none);
`scheme` is `auto` (theme colours) or `mono` (black & white). The file is removed
when the UI closes and no live scene is running; the live process removes its own
`<cache>/atlas-bg/live.pid` on exit. `--status` prints the file (or a
`present:false` object). `--status` reflects the saved `live_scheme` unless
`--scheme` is given.

**Consumes (optional):** Mango's named palettes from
`$XDG_CONFIG_HOME/mango/themes.conf` (fallbacks `~/.config-mango/mango/themes.conf`,
`~/.config/mango/mango/themes.conf`), the active wallpaper pointer from Mango's
`mango-theme/wallpaper` cache, `~/.local/bin/theme-wallpaper` for static applies (with
a direct `swaybg` fallback, or `MIRA_DIRECT_WALLPAPER=1`), and `mmsg` for
`--reload-mango`.

## Files

```
src/core/mira.[ch]     core: paths, library scan, palette, config, apply, status
src/live/live.h        live engine API
src/live/font.c        original 5x7 glyph bitmaps
src/live/scene.c       seven scenes + theme/mono colour ramps
src/live/render.c      tile renderer + dirty-cell damage
src/live/wayland.c     wlr-layer-shell background client
src/ui/mira_ui.c       GTK3 animation picker + gallery
src/main.c             CLI entry
tests/                 core and live tests
data/                  mira.desktop.in + icon
protocol/              vendored wlr-layer-shell and xdg-shell protocol XML
docs/architecture.md   design notes
```

MIT licensed — see `LICENSE`.
