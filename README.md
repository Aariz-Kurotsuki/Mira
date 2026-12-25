# Mira — ATLAS Background

**Light, fast and safe wallpaper manager for the ATLAS desktop: a static wallpaper gallery plus seven original live glyph scenes drawn straight onto the Wayland background layer.**

![Mira home screen with a live Ringed Giant scene running](docs/screenshot-home.png)

## What is Mira?

Mira (`atlas-bg`) keeps your desktop background alive without video files, a GPU
pipeline, background daemons or polling. Every live animation is original glyph art
rendered by a tiny Wayland layer-shell client (libc + libm + wayland-client); the
lightweight GTK3 app is a live picker and static wallpaper gallery that stays
fully usable even when the live engine is not built.

Colours follow your active Mango theme, and static wallpapers are applied through
the same helper the rest of the ATLAS constellation uses, so the theme, palette and
background stay in sync.

## Platform support and limitations

Mira is built for the ATLAS desktop (MangoWM) and other wlroots-based Wayland
compositors such as **Sway** and **Hyprland**. **KDE Plasma and GNOME are not
supported, and support for them is not planned.**

| Capability | MangoWM (ATLAS) | Sway / Hyprland / other wlroots | KDE Plasma (KWin) / GNOME (Mutter) |
| --- | --- | --- | --- |
| Mira window: live picker, animated previews, scheme toggle, gallery browsing, search, config | Works | Works | Works (the GTK3 window itself opens and previews scenes) |
| Live glyph scenes (`--live`, *Apply live*) | Works | Works (compositor must offer `wlr-layer-shell`) | **Does not work** |
| Apply a static wallpaper (`--apply`, gallery click) | Works via `theme-wallpaper` | Works if `swaybg` is installed (or your own `~/.local/bin/theme-wallpaper`) | **Does not work** |
| Theme colours from Mango `themes.conf` | Works | Falls back to the built-in default palette | Falls back to built-in default palette |
| *Theme colours / Black & white* toggle | Works | Works (`mono` always works; `auto` uses the default palette without Mango) | Works in the window; live scenes cannot be shown |
| `--reload-mango`, Mango active-wallpaper pointer | Works | No-op / unavailable | No-op / unavailable |
| Stop live (`--stop-live`) | Works | Works for a live process Mira started | Nothing to stop |

Details:

* **What works on Sway / Hyprland / wlroots:** the full window and all seven live
  scenes, drawn on the Wayland `background` layer through `wlr-layer-shell`
  (namespace `atlas-bg-live`). Static applying uses `swaybg`; the previews and the
  live wallpaper use the built-in default palette because Mango's `themes.conf` is
  absent. Config and state follow XDG paths (`XDG_CONFIG_HOME`, `ATLAS_CACHE_DIR`,
  `XDG_CACHE_HOME`, else `~/.cache/atlas-bg`), not Mango's cache.
* **What does not work on KDE Plasma / GNOME:** KWin and Mutter do not implement
  `wlr-layer-shell`, so `atlas-bg --live` prints *"Wayland compositor does not
  support wlr-layer-shell"* and exits, leaving your wallpaper untouched. Static
  applying only knows the Mango `theme-wallpaper` helper and the `swaybg` fallback,
  so there is no Plasma or GNOME backend: `--apply` exits with an error message and
  gallery clicks report the failure in the status bar. No Plasma/GNOME live or
  static integration is planned.
* **X11:** the GTK3 window runs under X11 or XWayland, but live wallpapers require
  a Wayland compositor with `wlr-layer-shell`.
* **Build-time fallbacks:** without GTK3 the window is a stub; without
  `wayland-client`/`wayland-scanner` the live engine is a stub that reports live
  wallpapers as unavailable.

## Screenshots

Full home page (all seven scene cards, their animated previews and the quick actions):

![Mira home page showing all seven animation styles and quick actions](docs/screenshot-scenes.png)

Static wallpaper gallery with theme filters, framed thumbnails and active markers:

![Mira wallpaper gallery view](docs/screenshot-wallpapers.png)

## Features

* **Redesigned live picker UI** — a theme-palette-driven window with a sidebar
  (*Live wallpapers* / *Wallpapers*), an active-theme chip and a status bar. The
  home screen opens with a **hero panel** that plays an animated preview of the
  currently running live scene (*LIVE NOW*), or shows a static thumbnail with
  *NOW SHOWING* when nothing live is running, plus **Open gallery** / **Stop live**
  buttons.
* **Seven animation styles** — each shown as an animated 48x18 preview card
  (288x162 px, framed on black) with its title, description, **Apply live** button
  and an **ACTIVE** badge on the running one. A segmented **Theme colours /
  Black & white** toggle switches the palette for previews, the live wallpaper
  and the saved preference together.
* **Quick actions** — *Re-apply theme*, *Wallpapers folder* and *Reload Mango* are
  one click away on the home screen.
* **Static gallery** — browses your wallpaper library, filters with theme pills,
  caches 240x135 framed thumbnails, shows theme/variant meta, an **ACTIVE** badge
  and ellipsized filenames, and applies through `~/.local/bin/theme-wallpaper`
  so Mango stays in sync.
* **Theme sync** — reads Mango's named palettes from `themes.conf` for the UI
  chrome, the preview cards and the live scenes.
* **True-black palettes** — live ramp entry 0 is always `#000000` in both the
  theme (`auto`) and black-and-white (`mono`) schemes. Deep shadow tiers mix black
  with the theme blue (26% and 50%), and the mono scheme builds a grayscale ramp
  from a black background upward.
* **Light and fast** — frame-callback paced rendering, zero CPU when the
  background is hidden, dirty-cell rendering with a pre-built tile cache, and no
  video decoding, GPU pipeline or polling loops.
* **Safe by design** — guarded reads, atomic writes, stale pidfiles ignored,
  processes verified through `/proc/<pid>/cmdline` before any signal is sent, and
  graceful failure when the compositor has no `wlr-layer-shell`.

### Animation styles

| Id | Name | Description |
| --- | --- | --- |
| `tide` | Glyph Tide | Drifting two-tone ASCII waves |
| `aurora` | Aurora Curtains | Drifting ribbons of glyph light |
| `stars` | Star Drift | Parallax stars and shooting stars |
| `pulse` | Ripple Pulse | Slow rings echoing from the center |
| `kyoto` | Torii Dusk | Vermilion shrine gate under a moonlit sky |
| `neon` | Neon Rain | Rain drifting over a lit city skyline |
| `orbit` | Ringed Giant | A banded planet and tilted rings in slow orbit |

## Usage

```sh
atlas-bg                                        # open the Mira window (same as --ui)
atlas-bg --live --scene tide                    # run a live wallpaper in the foreground
atlas-bg --live --scene aurora --fps 30
atlas-bg --live --scene tide --scheme mono      # black & white live scene
atlas-bg --live --scene orbit --mono            # shorthand for --scheme mono
atlas-bg --scenes                               # list animation styles (--json for JSON)
atlas-bg --once --scene stars --dump frame.ppm  # render one frame to a PPM and exit
atlas-bg --stop-live                            # stop live, restore the static wallpaper
atlas-bg --apply ~/Pictures/Wallpapers/Nord/Dark/foo.png
atlas-bg --list [--json]                        # list the wallpaper library
atlas-bg --status                               # print the constellation status JSON
atlas-bg --reload-mango                         # mmsg dispatch reload_config
atlas-bg --dir <path>                           # override the library root for one run
atlas-bg --version | --help
```

### In the window

* The sidebar switches between **Live wallpapers** and **Wallpapers**.
* **Ctrl+F** jumps to the gallery search entry; **Esc** closes the window.
* Set `MIRA_VIEW=wallpapers` to open the window directly on the gallery view
  (used for the gallery screenshots above).

## Configuration

Optional file at `~/.config/atlas-bg/config.conf` (`XDG_CONFIG_HOME` aware).
Unknown keys are ignored; missing or unreadable values fall back to defaults.

| Key | Values | Default | Notes |
| --- | --- | --- | --- |
| `wallpaper_dir` | absolute path | `~/Pictures/Wallpapers` | Library root; values not starting with `/` are ignored |
| `launcher` | `0` / `1` | `1` | Boolean flag; `0`, `off` or `false` turns it off |
| `width` | `480`..`4096` | `1120` | Window width in pixels |
| `height` | `320`..`4096` | `680` | Window height in pixels |
| `live_scheme` | `auto` / `mono` | `auto` | `auto` = theme palette, `mono` = black & white |

```ini
wallpaper_dir = /home/me/Pictures/Wallpapers
launcher = 1
width = 1120
height = 680
live_scheme = auto
```

The home screen's scheme toggle saves `live_scheme`; `--scheme auto|mono` (or
`--mono`) overrides it for direct runs. The live frame rate defaults to 24 fps and
is clamped to 1..60 (`--fps`). Runtime state lives under `<cache>/atlas-bg/`:
`status.json` and, while a live scene runs, `live.pid`.

## Build, test, install

Dependencies: a C99 compiler, `make` and `pkg-config`; GTK3 for the UI (the build
falls back to a UI stub without it); `wayland-client` and `wayland-scanner` for live
wallpapers (the vendored `protocol/wlr-layer-shell-unstable-v1.xml` and
`protocol/xdg-shell.xml` are compiled into the binary; without wayland-client the
live engine falls back to a stub and reports itself unavailable).

```sh
make                          # builds ./atlas-bg
make test                     # runs tests/test_core (109 checks) and tests/test_live (2031 checks)
make install                  # PREFIX=/usr/local by default; also installs the .desktop file and icon
make install PREFIX=~/.local  # per-user install
make uninstall                # removes installed files
make clean                    # removes binaries and build/
```

## ATLAS constellation integration

Mira is a node in the ATLAS constellation (contract v1) under the node id
`atlas-bg`.

**Publishes:** `<cache>/atlas-bg/status.json`, where `<cache>` is
`ATLAS_CACHE_DIR`, else `XDG_CACHE_HOME`, else `~/.cache` (Mango sessions use
`~/.cache-mango`). The file is written atomically by the UI and by the live
process:

```json
{"node":"atlas-bg","contract":1,"version":"0.1.0","present":true,"pid":1234,
 "updated":1798224447,"wallpaper":"/home/me/Pictures/Wallpapers/Dracula/Dark/minimal-kraken.png",
 "theme":"dracula","variant":"dark","count":103,"view":"home","state":"live",
 "live_scene":"tide","scheme":"auto","last_action":"live"}
```

`state` is `live` while a live scene runs, `applying` during a wallpaper change
and `idle` otherwise. `live_scene` names the active animation (empty when none);
`scheme` is `auto` (theme colours) or `mono` (black & white). The file is removed
when the UI closes and no live scene is running, and the live process removes its
own `<cache>/atlas-bg/live.pid` on exit. `--status` prints the file (or a
`present:false` object) and reflects the saved `live_scheme` unless `--scheme` is
given.

**Consumes (optional):**

* Mango's named palettes from `$XDG_CONFIG_HOME/mango/themes.conf` (fallbacks
  `~/.config-mango/mango/themes.conf` and `~/.config/mango/mango/themes.conf`).
* The active wallpaper pointer from Mango's `mango-theme/wallpaper` cache.
* `~/.local/bin/theme-wallpaper` for static applies, with a direct `swaybg`
  fallback (force it with `MIRA_DIRECT_WALLPAPER=1`).
* `mmsg` for `--reload-mango` (`dispatch reload_config`).

## Project layout

```
src/core/mira.[ch]     core: paths, library scan, palette, config, apply, status
src/live/live.h        live engine API
src/live/font.c        original 5x7 glyph bitmaps
src/live/scene.c       seven scenes + theme/mono colour ramps
src/live/render.c      tile renderer + dirty-cell damage
src/live/wayland.c     wlr-layer-shell background client (wayland_stub.c fallback)
src/ui/mira_ui.c       GTK3 live picker + gallery (mira_ui_stub.c fallback)
src/main.c             CLI entry
tests/                 test_core.c and test_live.c
data/                  mira.desktop.in + atlas-bg.svg icon
protocol/              vendored wlr-layer-shell and xdg-shell protocol XML
docs/architecture.md   design notes
docs/scenes.md         scene and palette reference
```

## License

MIT — see [LICENSE](LICENSE).
