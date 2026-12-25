# Mira live scenes

Mira draws seven from-scratch glyph animations ("live wallpapers") as ASCII-style cell art. Every scene is a pure
function of its `MiraLiveState` (`scene`, `seed`, `t`, scheme and RNG) and the grid size, so the same code drives the
UI previews, `--once` frame dumps and the fullscreen Wayland background. List them with `atlas-bg --scenes` (`--json`
for machine-readable output).

| id | Display name | Description (from `--scenes`) |
| --- | --- | --- |
| `tide` | Glyph Tide | Drifting two-tone ASCII waves |
| `aurora` | Aurora Curtains | Drifting ribbons of glyph light |
| `stars` | Star Drift | Parallax stars and shooting stars |
| `pulse` | Ripple Pulse | Slow rings echoing from the center |
| `kyoto` | Torii Dusk | Vermilion shrine gate under a moonlit sky |
| `neon` | Neon Rain | Rain drifting over a lit city skyline |
| `orbit` | Ringed Giant | A banded planet and tilted rings in slow orbit |

The first four are compact procedural scenes; **Torii Dusk (`kyoto`)**, **Neon Rain (`neon`)** and **Ringed Giant
(`orbit`)** are the detailed scenes, each with a per-cell cached base picture plus animated layers.

## Scene reference

All ramp indices below refer to the 16-entry palette in [architecture.md](architecture.md#palette).

* **`tide` — Glyph Tide**: a wave field inset to 86% of the columns, horizontally centred and sitting in the lower
  part of the grid, with a sin² vertical envelope that fades cells toward the bottom. Two travelling sinusoids
  (weights 0.66 and 0.34) set a height that picks one of six glyphs `. : - = + #`; the loop is seamless over 2 s and
  drifts left. The top tier `#` uses ramp 15, every other tier uses ramp 2 in auto (ramp 8 in mono), which gives the
  two-tone look.
* **`aurora` — Aurora Curtains**: three vertical ribbons centred at 20%, 50% and 80% of the width sway, widen and
  lengthen on slow phases (0.16–1.9 rad/s), with a fast fold pattern across each ribbon and brightness falling off
  toward the ribbon edge and with depth. Intensity maps to `. : + | #` with occasional `/`, `\` strokes and `*`
  sparks; each ribbon has its own 4-step colour list for tiers 1-4 (blue, cyan, cyan highlight, white;
  green, green, cyan highlight, white; magenta, magenta, magenta highlight, white) and sparse stars twinkle in the top
  55% of the grid.
* **`stars` — Star Drift**: three parallax star layers hashed from 512x128 tiles drift left at 0.18, 0.42 and 0.90
  cells/s (with a 30% downward component); densities rise 2.4%, 4.2%, 6.0% and the nearest layer is drawn last,
  overwriting farther ones. Twinkling glyphs step from `.`/`+` on the far layer through `x`, `*`, `+`, `o`, `O` up to
  `@` on the near layer (ramps 2–15: shadow blue to yellow, magenta and white). One shooting star spawns at random
  every ~3–6 s for 0.72–1.12 s, with a `@`/`*` head and a tapering diagonal tail of `/`/`\`, `-` and `.`.
* **`pulse` — Ripple Pulse**: rings expand from the grid centre around a `@` core (ramp 15) and a small `o`/`.` ring
  (ramp 13). Two interleaved bands are used: fine rings every 0.155 units at 0.34 rings/s (fading out at radius 0.95)
  and wider, half-offset rings every 0.235 units at 0.21 rings/s (radius 1.20). Glyphs follow `. : + * #` with
  per-cell dithering; the ring colour cycles cyan (5/13), magenta (7/14) and accent/text (4/3) every three rings, with
  the brighter step used from tier 3 up.
* **`kyoto` — Torii Dusk** (detailed): the cached base holds a layered moon disc with faint halo in the upper left,
  two mountain ridges (`#` bodies, `^` crests in shadow-blue tiers) and a vermilion torii gate — curved top lintel,
  lower beam, centre strut and two slightly leaning pillars — reflected in water below y = 0.675. Live layers add
  twinkling stars above y < 0.56 (only in empty cells), three slowly drifting cloud bands drawn across the sky and
  over the moon, a water shimmer, a wobbling moon-reflection column that widens with depth, broken reflections under
  both pillars, and 44 petals (`* . , ;` in ramp 12/7) falling down-right with a sinusoidal sway and wrapping at the
  edges.
* **`neon` — Neon Rain** (detailed): the cached base builds three skyline depth layers (roof lines near 0.52, 0.445
  and 0.335, slices 0.082 wide) with `#` bodies in shadow-blue tiers, `|` sides, `=` parapets, rooftop antennas, grids
  of lit windows (`+ : *` in yellow, orange, blue, cyan, magenta, white; 34/44/52% occupancy per layer), two vertical
  neon sign bars and sparse sky dots; water below y = 0.745 carries `~ - .` glints. Live layers add wet-water
  reflections re-hashed three times per second, two blinking orange rooftop beacons, and 24–260 slanted raindrops in
  two depths — far `.` (0.72–1.07 grid/s) and near `/` (1.05–1.55 grid/s, some with a trailing `.`) — falling while
  drifting left.
* **`orbit` — Ringed Giant** (detailed): the cached base renders a banded gas giant (radius 0.255, centred) lit from
  the upper left, with two latitude band frequencies mapped onto the 9-glyph ramp `. : - = + * # % @` (deep blue in
  shadow, rising through fg, yellow, orange and magenta to white at the highlight), a sparse star field, and the
  planet's tilted ring ellipse (tilt −0.32 rad, semi-axes 0.455 x 0.112) stored as a normalized radius per cell. The
  rings are drawn live as stippled `= ~ - .` bands with slow shimmer and a darker Cassini gap at radius 0.80–0.85,
  passing in front of the planet on the near side and hidden behind it on the far side. The storm is a soft, textured
  oval swirl centred near planet coordinates (0.10 + 0.07 sin(0.11 t), 0.15) with radii 0.25 x 0.10: a spiral arm
  modulates its brightness into `~ * # %` (ramp 8, orange, red) and roughly a quarter of cells are skipped so the
  planet bands stay visible. One small moon (`@ O .`, radius 0.030) follows an ellipse of aspect·0.36 x 0.20 at 0.22
  rad/s.

## Live previews

* **Home cards** render each scene at 48x18 cells (288x162 px); the **hero preview** uses 40x15 cells (240x135 px) for
  the running scene. Both use their own `MiraLiveState` (seed `7 + scene`, warmed 26 steps) and are stepped by the 250
  ms preview timer.
* The **live engine** calls the same `mira_live_draw` at fullscreen resolution; all scenes work in normalized
  coordinates scaled by the grid aspect, so a card is a true miniature of the wallpaper.
* To check a single frame without starting a live wallpaper: `./atlas-bg --once --scene <id> --dump frame.ppm` renders
  53x20 cells (318x180 px) after a 32-step warm-up at 1/24 s and writes a binary PPM (P6) using the active wallpaper's
  palette, or grayscale with `--scheme mono`/`--mono`.
* Reference screenshots: [screenshot-home.png](screenshot-home.png) (home with hero preview and cards),
  [screenshot-scenes.png](screenshot-scenes.png) (full scene list),
  [screenshot-wallpapers.png](screenshot-wallpapers.png) (static gallery).

## Colour schemes

* `auto` (*Theme colours*) resolves the active wallpaper's Mango theme palette from `themes.conf`; `mono` (*Black &
  white*) ignores the palette and uses a pure 16-step grayscale ramp.
* Switch schemes from the Home header toggle (**Theme colours** / **Black & white**), which saves `live_scheme`,
  re-renders all previews immediately and restarts a running live scene with the new scheme. For direct runs use
  `--scheme auto|mono` (aliases `theme`, `bw`, `b&w` are accepted) or `--mono`; those override the saved `live_scheme`
  for that run only. `--live` and `--once` otherwise follow `live_scheme` from `~/.config/atlas-bg/config.conf`.
* **True-black backdrop**: ramp entry 0 is always `#000000` in both schemes (the theme background colour is never
  painted), so empty cells and the space around the art are true black. In `auto` the deep shadow tiers 1 and 2 are
  black mixed with the theme blue at 26% and 50%; in `mono` the ramp starts at lightness 0. In black & white every
  scene renders in grayscale, and `tide` explicitly swaps its mid tone to ramp 8.
* **Soft storm on Ringed Giant**: the storm oval is not a solid `@` blob. Only in-oval cells whose hash passes a
  1-in-4 filter are painted, and each is graded by a spiral-arm function into `~`, `*`, `#` or `%`, so the planet's
  bands and shading show through the swirl.

## Adding a scene

1. `src/live/scene.c`: append `{ "id", "Display Name", "One-line description" }` to `mira_scenes[]`. The array
   position is the scene index used everywhere (CLI, layer-shell runner, status JSON); `MIRA_SCENE_COUNT` is derived
   from the array.
2. `src/live/live.h`: `MIRA_LIVE_MAX_SCENES` is 8 and sizes `g_scene_cache[]` in `scene.c`; there is room for one more
   scene, raise it before going beyond eight.
3. Write `static void draw_<id>(const MiraLiveState *st, MiraGrid *g, double aspect)` in `scene.c`. The grid is
   cleared before the call; write cells with `put_cell()` (or `g->cur`) using `fg` in 1..15, and drive motion from
   `st->t` and `st->seed` so output stays deterministic. Use the scene's `SceneCache` (`g_scene_cache[scene]`: `hash`,
   `xcol`, `yrow`, sin/cos tables, optional `dist`, `stars`, `base`) instead of per-frame trig where possible.
4. Register the scene in the `switch (scene)` of `mira_live_draw()`. If it needs static art, add `build_<id>_base()`
   and call it from `build_scene_base()`; enable the matching `need_base`/`need_dist`/`need_stars`/`need_wave` flags
   in `scene_cache_get()` (including its allocation check and the free path in `scene_cache_free()`).
5. Only branch on `st->scheme == MIRA_LIVE_SCHEME_MONO` if an index must differ in black & white (as `tide` does);
   otherwise the mono ramp already guarantees grayscale output.
6. `src/main.c`: update the `--scene` id list in `print_help()` and in the `--scene needs an id (...)` error message.
7. `tests/test_live.c`: update `test_scenes_meta()` (`mira_live_scene_count() == 7`, the `ids[7]` table,
   `mira_live_scene_info(7) == NULL`); the other tests loop over `mira_live_scene_count()` and will pick the new scene
   up automatically (non-empty frames at 40x15 and 120x40, no out-of-range `fg`, grayscale in mono, deterministic
   output).
8. Nothing to change in `src/live/wayland.c` (scene-agnostic) or the UI (the home grid loops over
   `mira_live_scene_count()` and the chip text is derived from it). Build, run `make test`, and inspect a frame with
   `./atlas-bg --once --scene <id> --dump frame.ppm`.
