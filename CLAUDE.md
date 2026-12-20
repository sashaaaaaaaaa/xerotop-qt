# xerotop-qt — working notes

A gkrellm-style, battery-conscious Wayland (wlroots/layer-shell) system-monitor
bar in C++ + Qt6. Fork of [xerotop](https://github.com/LXXero/xerotop), which it
reimplements in C++/Qt6 while keeping the config and theme schema. Meters,
taskbar, tray and preferences live in one process.
Preferences (`xerotop-qt --prefs`, or the bar's context menu) are in-process Qt6
Widgets and apply edits live through `BarController` — there is no D-Bus control
interface. GPL-3.0-or-later.

## Layout

- `cpp/app/` — `main.cpp` bootstrap, `--prefs` activation, single-instance
  local socket (`single_instance.{h,cpp}`).
- `cpp/bar/` — `bar_window.{h,cpp}` owns the layer-shell window, live-apply
  tiers and the central scheduler. `bar_controller.{h,cpp}` is the in-process
  apply/state/revision contract used by prefs. The bar is edge-docked by
  default; `bar.floating` pins its top-left with margins, sizes it to the panel
  layout and turns the background into a drag handle. Dragging applies through
  the controller on release and persists only `bar.floating`/`x`/`y` with
  `saveBarPlacement()`, so comments and unsaved prefs edits survive. Layer-shell
  reports no surface position, so each drag target is derived from the last
  position the compositor has applied, never from the last request — otherwise
  fast motion compounds. The drag is paced by the window's frame-callback update
  request (`QWindow::requestUpdate`), not by widget paints, which can run several
  times per compositor frame; one target is derived per frame from the newest
  pointer sample. The release commits the last motion target, because Wayland
  button events repeat a stale surface-local position. Even so, a surface-local
  sample is not tied to a commit: the compositor may dispatch it against the
  previous position, and on KWin the frame callback often fires inside the
  compositor's apply delay (about one refresh), so the newest sample is stale
  and the bar shakes. `XEROTOP_DRAG_TRACE=<file>` records a drag as CSV
  (`cpp/bar/drag_trace.h`, off by default) and `tools/analyze_drag_trace.py`
  summarises it, including how often the newest sample was stale. Layer-shell-qt binds the
  output only when it creates the surface, and the compositor closes that surface
  when an output disappears (DPMS/hotplug). An output change therefore queues a
  hide/show cycle to remap a fresh layer surface on the current target screen;
  this preserves panels and graph history, unlike `apply()`.
- `cpp/bar/panels/` — panel builders. Panel kinds: `header clock cpu cores
  memory gpu disk net sensors battery volume brightness keyboard wx mail top
  uptime tasks tray`.
- `cpp/bar/platform/` — process-lifetime Wayland/D-Bus hosts: taskbar, tray,
  icon lookup, power state, automatic (portal) theme switching.
- `cpp/common/` — std/toml++ schema authority (no Qt): `Config`/`PanelConfig`
  (TOML at `~/.config/xerotop-qt/config.toml`), theme resolution, palette,
  panel kinds, sensor/header tables, tier classifier, comment-preserving
  `mergeConfigText`, strict+backup+atomic save. Vendored header is
  `third_party/toml.hpp`.
- `cpp/prefs/` — Qt6 Widgets preferences app. `document.{h,cpp}` is the
  comment-aware editable TOML model; pages live under `pages/`; `bridge.{h,cpp}`
  wraps common helpers for the UI. Applies go directly through the live
  `BarController` (no client/D-Bus object).
- `themes/<name>.toml` — distributable palette + font presets; embedded into the
  binary at configure time (`EMBEDDED_THEME_NAMES` in `CMakeLists.txt`).
- `assets/` — `cc.xeron.xerotop-qt.desktop`, `cc.xeron.xerotop-qt-prefs.desktop`
  and the icon, all using the `xerotop-qt` ids.
- `docs/themes.md` — theme author reference: preset vs pack, discovery order,
  the full schema and defaults, surfaces/krell frames, the krellix importer and
  its limits (and that gkrellm themes are not parsed).

## Build / run

- `make build` → `build/cpp/app/xerotop-qt` (CMake Release). `make run` launches
  it; `make restart` hot-swaps the running bar; `make test` runs `ctest`.
- `make install` goes through CMake (`DESTDIR`/`PREFIX` aware): binary, both
  desktop entries, icon and license. `make link` symlinks the dev binary into
  `~/.local/bin` so a rebuild updates `xerotop-qt`.
- To restart the running bar: `xerotop-qt --quit && setsid -f xerotop-qt
  >/dev/null 2>&1`. The quit message lets the bar persist its final floating
  placement before exit; `make restart` uses it with a `pkill` fallback.
- A second `xerotop-qt` (or `--prefs`/`--quit`) sends an activation message over
  the single-instance socket; it does not spawn a second bar or process.

## Live-apply tiers (preserve graph history!)

The bar deliberately avoids full rebuilds so scrolling graph history survives an
edit. Use the lightest tier that does the job:

- `restyle()` — CSS only (colors, fonts, opacity, **corner radius**). No rebuild.
- `relayout()` — window geometry (monitor, edge anchors, length, align, floating
  placement `x`/`y`). No rebuild.
- `apply_mail()` / `apply_header()` — mail + header-command edits, applied live
  (the click handlers read their command live) without a rebuild.
- Threshold edits (`warn_above`, `alarm_above`, `warn_below`, `alarm_below`),
  `text_format`, `omit_nice` (while `cpu_stack` is on), theme scale/profile
  edits, `graph_fixed_grids`, `chart_text_corner` / `overlay_text_corner`, and
  `[bar] follow_theme_charts` use `restyle()`: the live config reaches
  panel update callbacks through `Panel::refreshConfig`, so no rebuild happens.
  Threshold checks run inside existing `panel.update` paths, with no new timer
  or sampler; the next sample recolours the reading/meter. Interval edits use
  the light scheduler refresh; toggling `cpu_stack` changes the series count
  and is the one compatibility key that takes the full tier.
- `apply()` — **full rebuild**: drops and recreates every panel, resetting all
  graph history. Only for structural changes (add/remove/reorder panels, edge
  flip, panel-content toggles).

`BarController::apply()` is versioned: prefs sends the revision its document was
based on and rejects stale replies; on a stale rejection prefs rebases bar-owned
keys (`theme`, `temp.sensor`, `header_button`, `bar.floating`/`x`/`y`) and
retries once, rather than reverting a theme the bar switched itself. It emits
`stateChanged()` synchronously from inside `apply()`, so
`PrefsWindow::handleState()` runs before `applyNow()` finishes — respect
`m_dirty`/`m_themeDirty` there.

Qt text fields commit on `editingFinished` (Enter **and** focus-out) — do not
wire only `returnPressed`, or "type + Save" silently drops the edit. Spins,
combos and checks write immediately.

Comment-preserving save: prefs merges the edited document into the text it
loaded with `mergeConfigText(original, edited)`, then writes through the common
strict writer (backup + atomic replace).

## Qt prefs theming

- Native by default: never call `setStyle`/`setPalette` unless fallback mode is
  selected. `followsUserTheme()` honours `QT_QPA_PLATFORMTHEME`,
  `QT_STYLE_OVERRIDE`, explicit `-style` args and non-stock style plugins
  (qt6ct, Kvantum, Breeze, …).
- `--theme=native|fallback|auto`; `auto` only falls back to a Fusion palette
  when nothing else is configured.
- Icons come from `QIcon::fromTheme`; colour swatches are custom-painted, not
  QSS backgrounds, so they survive Kvantum/Breeze.

## Adding themes  ⚠️

Themes live in `themes/<name>.toml` and are **palette + fonts + metrics only**. A
theme may technically also carry `[[header]]` and `[[sensors]]` tables, but a
theme switch **applies those to the user's config** — i.e. it overwrites the
user's header buttons / sensor colors. That machinery exists only for the prefs
"Save + panel colors" button (theme bundles are resolved in C++ by
`selectTheme()`). **When adding a distributable color preset, include ONLY the
scalar palette/font fields (plus the optional style tables below) — no
`[[header]]` or `[[sensors]]` blocks.** (`gkrellm`/`nyz` are correct references;
strip any header blocks you copy from a theme made via "Save + panel colors".)
`gkrellmdefault` is the embedded palette counterpart of the built-in GKrellM
default artwork pack. The app materializes/refreshes the built-in GKrellM packs
in its data themes directory at startup (version-stamped); a user copy in
`~/.config/xerotop-qt/themes` still wins by normal theme resolution and is never
overwritten.

Required fields (see any theme or `Theme::default()`): `font_family`, `background`,
`foreground`, `label`, `muted`, `font_small/normal/large`, `green cyan amber red
violet`, `led_on`, `graph_background`, `graph_background_opacity`. Use a Nerd Font
for `font_family` or the glyphs render as tofu (default: `FiraCode Nerd Font Mono`).

Two optional top-level keys set the text-role weights: `label_bold` (default
`true`) and `value_bold` (default `false`). Krellix imports flip both, and the
keys are only written when they differ from those defaults.

Optional accent keys, each written only when set: `clock` (empty keeps `label`)
and `clock_bold` (default `true`), `panel_border_color` /
`panel_border_opacity` (empty keeps `muted` at 50% alpha), and `text_meter_bg` /
`text_meter_bg_opacity` for text-only meter rows such as uptime. All of them
apply live through `restyle()`, keeping graph history.

Optional style tables (omitted = current defaults, so old themes render
unchanged). All three apply live through `BarWindow::restyle()` — no panel
rebuild, graph history survives:

```toml
[metrics]                 # spacing/sizing overrides
panel_padding = 4         # panel inner padding
panel_spacing = 2         # gap between widgets inside a panel
row_spacing = 4           # label/meter/reading gap in a row
meter_height = 0          # 0 = use [bar] meter_thickness
chart_height = 24         # standard chart height (mini charts keep theirs)
chart_grid_lines = 0      # horizontal grid lines; 0 disables
chart_grid_width = 1
icon_width = 24
panel_border = 0          # panel border width; 0 disables

[graph]
grid_color = "#667788"
grid_opacity = 0.18
line_width = 1
fill_opacity = 0.35

[meter]
style = "glossy"          # glossy | flat | krell | slider
track = "#ffffff"
track_opacity = 0.10
indicator = ""            # empty = use the series/palette colour
```

A panel's `graph_height`/`graph_width` still win over the theme, and a non-zero
`[bar] meter_thickness` still wins over `[metrics] meter_height`.

### Theme packs (image surfaces)

A theme may also be a directory:

```text
themes/<name>/theme.toml
themes/<name>/assets/...
```

```toml
[surfaces.bar]
image = "assets/bar.png"
mode = "nine-slice"       # tile | stretch | nine-slice
slice = 4                 # nine-slice corner/edge size
opacity = 1.0
tint = "#000000"
tint_opacity = 0.0

[surfaces.panel]
image = "assets/panel.png"

[surfaces.chart]
image = "assets/chart.png"
mode = "tile"

[surfaces.grid]
image = "assets/grid.png"
mode = "stretch"          # horizontal strip stamped at each chart grid row

[surfaces.meter_track]
image = "assets/track.png"
mode = "tile"

[surfaces.meter_indicator]
image = "assets/krell.png"
mode = "stretch"
frames = 32               # horizontal sprite sheet; frame follows the value
```

Surface paths are relative to the pack and confined to it: absolute paths, `..`
and symlinks escaping the pack are rejected, and a missing image falls back to
the palette-painted look. Packs resolve live through `restyle()`, so editing
metrics or surfaces keeps graph history. `panel_border`/`[surfaces.panel]` paint
behind panel contents; per-kind `[surfaces.panel_<kind>]` wins over the generic
panel. `[surfaces.chart]` replaces the chart background; `[surfaces.grid]` is a
stretched horizontal strip stamped at each grid row (GKrellM caps it at two
pixels, and a missing strip falls back to solid `grid_color` lines);
`[surfaces.meter_track]`/`[surfaces.meter_indicator]` back level meters
(`CoresMeter` stays palette-painted). `[surfaces.frame_top/bottom/left/right]`
reserve matching layout margins and transpose on a horizontal bar;
`[surfaces.top]` is the leading banner. `[surfaces.panel_icon_<kind>]` paints
beside the heading of the kinds that have one, while kinds without a heading
slot use it in place of their inline glyph.

Theme discovery order (first match wins):

1. `~/.config/xerotop-qt/themes/<name>.toml`
2. `~/.config/xerotop-qt/themes/<name>/theme.toml`
3. the same two forms under `$XDG_DATA_HOME/xerotop-qt/themes` and each
   `$XDG_DATA_DIRS` entry + `/xerotop-qt/themes`
4. embedded preset
5. built-in default

To ship a theme built into the binary, add its name to `XEROTOP_EMBEDDED_THEME_NAMES`
in `CMakeLists.txt` — the configure step generates the embedded table, so it shows
in the prefs picker without a config-dir copy. Embedded presets are flat palettes;
artwork lives in user/system packs. Saving a pack in prefs writes its
`theme.toml` in place, and "Save as" copies referenced assets into the new pack
(or fails with a status message rather than writing missing paths). The
**Delete…** button removes the active theme only when its copy lives in
`~/.config/xerotop-qt/themes` (preset file or pack directory), after a
confirmation; embedded presets and system packs stay read-only.

The Theme tab edits the active theme document live: font family/sizes, palette
swatches, appearance metrics (padding/spacing, meter/chart height, grid
lines/width, icon width, panel border), chart grid colour/opacity/line width/
fill opacity, the chart-text overlay default corner, and meter style (including
slider)/track/indicator. Each control writes through `themeDoc()` and
`themeEdited()` (which marks `theme` dirty), so an edit applies through the
normal `BarController` path; metric/surface-only changes use `restyle()` and
keep graph history. Pack artwork itself stays read-only.

Overlaid readings keep their historical bottom-row placement unless a theme
sets `chart_text_corner` or a panel sets `overlay_text_corner`. Values are
`auto`, `top-left`, `top-center`, `top-right`, `bottom-left`, `bottom-center`
and `bottom-right`; a panel override wins over the theme, and panel `"auto"`
restores the historical layout even when the theme chose a corner. Unset keys
are omitted, so existing themes/configs are unchanged.

### Importing krellix themes

The Theme tab's **Import krellix theme…** button is a one-way, read-only source
import (`cpp/prefs/theme_import.{h,cpp}`): it reads a krellix directory's
`theme.json` (≤ 256 KiB) plus the artwork it references, maps the supported
subset to a native pack under `themes/<name>/`, and copies only referenced
assets. It asks for the destination name, prefilled with the `name` from
`theme.json` (sanitized), falling back to the krellix directory name when the
JSON name is absent or reserved. It is not a krellix runtime and does not
promise pixel-identical results. `colors`, `fonts`, flat `images`
(`panel_bg`, `chart_bg`, `krell_track`, `krell` with frames,
`frame_top/bottom/left/right` and supported
`panel_icon_<kind>`), `surfaces.panel_bg`, `surfaces.panel_bg_<kind>`
(host/clock → header, mem → memory, proc → top, …), `surfaces.panel_bg_top`
(only with a positive `metrics.top_strip_height`), `surfaces.chart_bg` and the
label/value/clock `text_styles` shadows are mapped; gradient colours are
approximated by an area-weighted average of the stops (and keep their own
alpha), and imported colours include the panel border, clock and text-meter
background. Fonts carry both role weights and the clock weight. Imports start
from krellix's metric defaults, slim meters to two thirds of `krell_height` and
select the `slider` meter style. Existing packs keep their stored style until
they are re-imported.
Overlays, unsupported surfaces/images/frame edges, plugin-only panel kinds and
icons, network-only krell colours, accent/chart_overlay shadows and
`animation.json` are reported in the status line as not imported. Asset paths
must canonicalize inside the source directory; collisions ask for another name,
and a failed import removes the partial pack. GKrellM theme directories are a
separate read-only importer in the same tab (see `docs/themes.md`).

General page settings import accepts a krellix settings file or GKrellM
`user-config` and shows one preview checkbox per group. Panel order and
thresholds default off; placement and intervals default on when values are
found. Nothing is written until Apply, and thresholds land on the first panel
of each mapped kind (panel-wide limits). GKrellM `alert_config limits` values
are divided by `float_factor` (default 1000), and `alert_config values`
high/low flags decide which limits are imported.

## Packaging

- `packaging/aur/PKGBUILD` (`xerotop-qt-git`) builds from git and installs via
  `make install DESTDIR="$pkgdir" PREFIX=/usr` (a normal DESTDIR/PREFIX install;
  `make link` is the dev-only symlink shortcut). It ships the single binary and
  both desktop entries.
- Deps: `layer-shell-qt qt6-base ttf-firacode-nerd alsa-lib wayland libxcb`;
  makedeps add `git cmake pkgconf`; `brightnessctl` optdepend.
- Rebuild/install: `cd packaging/aur && makepkg -sfi`.
- `packaging/slackware/` packages the checkout it lives in (`SRC` defaults to
  the repo root, no `.info`/tarball): `cd packaging/slackware &&
  ./xerotop-qt.SlackBuild`. It builds with CMake and installs the normal
  `$PKG/usr` tree.

## Commits

Clean, professional, conventional-style messages (`theme:`, `header:`, `prefs:`,
`packaging:` …). No cutesy language in commits. Do not add a model-specific
co-author trailer unless the user asks for one.
