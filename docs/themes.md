# Themes

xerotop-qt looks come in two shapes: a **preset** (one `.toml` file with a
palette and fonts, optionally plus panel-specific tables) and a **pack** (a
directory with `theme.toml` and artwork). Both use the same TOML schema; a pack
simply adds `[surfaces.*]` tables whose paths point at images next to it.

The theme name in `config.toml` selects one:

```toml
theme = "default"        # built-in
theme = "nyz"            # themes/nyz.toml
theme = "anubis"         # themes/anubis/theme.toml (pack)
```

## Discovery and resolution order

The first match wins:

1. `~/.config/xerotop-qt/themes/<name>.toml` (preset)
2. `~/.config/xerotop-qt/themes/<name>/theme.toml` (pack)
3. the same two forms under `$XDG_DATA_HOME/xerotop-qt/themes`
4. the same two forms under each `$XDG_DATA_DIRS` entry +
   `/xerotop-qt/themes`
5. a preset embedded in the binary
6. the built-in default

A user file shadows a system pack of the same name. A malformed candidate is
skipped and later candidates are tried. Theme files are limited to 256 KiB, and
a theme name may only contain letters, digits, `-` and `_` (names starting with
a dot are rejected).

Embedded presets are flat palettes: artwork lives in user or system packs.
Saving a pack in the prefs writes its `theme.toml` in place; **Save as** copies
referenced assets into the new pack and fails with a status message rather than
writing a theme that references missing files. The Theme tab's **Delete…**
button removes the active theme when its copy lives in
`~/.config/xerotop-qt/themes` (a preset file or a whole pack directory), after a
confirmation. The built-in default, embedded presets and system-installed themes
cannot be deleted.

## Base schema

Every field is optional; values equal to the defaults below are omitted when a
theme is written back.

| Key | Default | Meaning |
| --- | --- | --- |
| `author` | (empty) | Credit shown in the Theme tab; written only when set |
| `font_family` | `FiraCode Nerd Font Mono` | Glyph font family |
| `font_small` | `10` | Sub-values, dates (px) |
| `font_normal` | `12` | Labels and values (px) |
| `font_large` | `18` | Clock (px) |
| `label_bold` | `true` | Bold the label role |
| `value_bold` | `false` | Bold the value role |
| `background` | `#101014` | Bar/panel background |
| `foreground` | `#ccddee` | Primary text |
| `label` | `#99aabb` | Secondary text / header accent |
| `muted` | `#667788` | Dim text and chart grid fallback |
| `clock` | (empty: `label`) | Clock time colour |
| `clock_bold` | `true` | Bold the clock time |
| `heading_position` | `0` | Heading position as a percentage of the panel width (`50` centres it) |
| `heading_yoff` | `0` | Heading top offset in pixels (0–64) |
| `chart_text` | (empty: `muted`) | Colour for readings drawn over a chart |
| `chart_text_alt` | (empty: `chart_text`) | Colour for secondary chart readings (GPU/disk) |
| `chart_text_overlay` | (unset: per panel) | Default for panels whose `overlay_text` is unset |
| `chart_text_corner` | (unset: `auto`) | Default overlay corner: `auto`, `top/bottom-left/center/right` |
| `panel_border_color` | (empty: `muted` at 50%) | Panel border colour |
| `panel_border_opacity` | `1.0` | Panel border opacity |
| `text_meter_bg` | (empty: none) | Background behind text-only meter rows |
| `text_meter_bg_opacity` | `1.0` | Text meter background opacity |
| `green` `cyan` `amber` `red` `violet` | palette colours | Graph series colours |
| `led_on` | `#5fd75f` | Keyboard LED |
| `graph_background` | `#000000` | Chart background |
| `graph_background_opacity` | `0.25` | Chart background opacity |

Config-level `[font]` sizes override the theme's font tiers.

Optional accents: `clock` colours the clock time (empty keeps `label`),
`panel_border_color` / `panel_border_opacity` colour the panel border (empty
keeps `muted` at 50% alpha), and `text_meter_bg` / `text_meter_bg_opacity` paint
behind text-only meter rows such as uptime. These keys are only written when
they are set.

The heading and chart-text keys reproduce GKrellM-style text layout. At the
defaults headings stay left-aligned and readings stay in their rows, so old
themes render unchanged. `heading_position = 50` centres the heading; the
reading usually moves onto the chart through `chart_text_overlay = true`.
These settings are editable in Preferences → Theme → Chart readings and
headings: the overlay default, primary and secondary reading colours, heading
horizontal position (0–100%), and vertical offset (0–64 px). A panel's own
`overlay_text` always wins, so it can opt out of a theme-wide overlay default.
CPU, memory, net, GPU and disk readings support the overlay; cores has no
history chart and keeps its reading in the row. All of these keys
apply through `restyle()`, so graph history survives a theme edit.

`chart_text_corner` chooses where an overlaid reading sits: `auto` preserves
the historical placement (bottom row, primary readings right and GPU/disk
secondary readings left), while `top-left`, `top-center`, `top-right`,
`bottom-left`, `bottom-center` and `bottom-right` place a compact reading in
that corner. A panel's `overlay_text_corner` in `config.toml` wins over the
theme default; unset inherits it, and `"auto"` explicitly restores the
historical layout even when the theme picks a corner. Top corners can overlap
the newest part of a trace. Theme `auto`/unset and panel unset are never
written as default-valued keys.

A theme written with **Save + panel colours** may also carry `[[header]]` and
`[[sensors]]` tables. Selecting it merges those into the user's config, so
distributable presets should not include them.

## `[metrics]`

Spacing and sizing overrides. All apply live through `restyle()`, so chart
history survives an edit.

```toml
[metrics]
panel_padding = 4         # inner padding of a panel box
panel_spacing = 2         # gap between widgets in a panel
row_spacing = 4           # label / meter / reading gap
meter_height = 0          # 0 = use [bar] meter_thickness
chart_height = 24         # standard chart height; mini charts keep theirs
chart_grid_lines = 0      # horizontal grid lines; 0 disables
chart_grid_width = 1
icon_width = 24           # 0 sizes icons from the label font
panel_border = 0          # panel border width; 0 disables
rx_led_x = 3              # net RX LED x; negative is from the right
rx_led_y = 6
tx_led_x = -3
tx_led_y = 6
```

The `*_led_*` keys position the net RX/TX indicators. They are used by the
GKrellM `[surfaces.net_leds]` decal and also by a net panel configured with
`net_leds = "dots"` / `"rect"` (which draw small palette lamps instead of an
image).
They use GKrellM's defaults and need not be written otherwise.

A non-zero `[bar] meter_thickness` still wins over `meter_height`. A per-panel `graph_height` wins over `[graph_defaults].graph_height`; if neither is set,
`chart_height` supplies the standard chart size. Per-panel `graph_width` likewise
wins over `[graph_defaults].graph_width`.

## `[graph]`

```toml
[graph]
grid_color = "#667788"
grid_opacity = 0.18
in_grid_color = "#aabbcc"   # optional: trace colour where it crosses a grid line
out_grid_color = "#ddeeff"  # optional: upload/download trace variant
grid_top_bottom = false     # GKrellM mode 0 draws the first/last grid rows
line_width = 1
fill_opacity = 0.35
```

`in_grid_color` / `out_grid_color` are only written when set; an empty value
keeps the single-colour trace. `grid_top_bottom` affects the grid rows drawn by
`[metrics] chart_grid_lines`: when true the first and last rows are included,
otherwise only interior divisions are drawn. All three apply through
`restyle()`, so graph history survives.

GKrellM alternatives (imported packs) may also carry variant metadata:

```toml
variant_of = "gkrellmdefault"   # base theme name
variant_label = "Warm text"      # shown in the prefs variant picker
```

These keys are descriptive only (written only when set). Preferences lists base
themes and shows a Variant selector for a base that has variants; selecting a
variant applies that theme name normally.

### Chart scale profiles (opt-in)

```toml
[graph]
scale_profile = "gkrellm"   # "gkrellm" | "krellix"; omitted = no profile
```

`scale_profile` records how the source app scaled its charts. The krellix and
gkrellm importers write it; it is **data, not a switch**. A theme carrying it
changes nothing until the user opts in, either globally or per panel:

```toml
# config.toml
[bar]
follow_theme_charts = true      # use the active theme's scale_profile

[[panel]]
type = "net"
graph_scale = "krellix"         # current | gkrellm | krellix; wins over the theme
graph_scale_max = 0             # optional cap on the top of the scale (% or KiB/s)
graph_fixed_grids = 0            # GKrellM Number of Grids: 0 = auto, 1-5 = fixed
```

Precedence is the panel's `graph_scale`, then the theme profile (only when
`follow_theme_charts` is true), then today's scaling. The General preferences
page exposes this opt-in as “Follow the active theme's graph scaling profile”.
`graph_scale = "current"`
pins a panel to today's scaling even when the theme is followed. With none of
these set, every chart scales exactly as before.

`graph_fixed_grids` is a profile modifier: `0` (or an absent key) keeps the
auto behavior below, while `1..5` fixes the grid-division count. Percent charts
keep a 0–100 top and draw `100 / N` per grid (or `cap / N` with `graph_scale_max`);
rate charts derive resolution from `maxval / N` and set the top to `resolution *
N`. It is inert without an active scale profile, and applies through `restyle()`
without rebuilding panels or dropping graph history. The panel detail page
exposes it as “Number of grids”.

| Panel kinds | `gkrellm` | `krellix` |
| --- | --- | --- |
| `cpu`, `memory`, `gpu` | fixed 0–100 | fixed 0–100 |
| `net`, `disk` | zero baseline, grid snapped to a 1-2-3-5-7 table (5-grid base unless `graph_fixed_grids` is set, sticky, recalibrates after 10 low draws), grid lines at each multiple | zero baseline, ceiling = max(1 KiB/s, 0.99 × previous, 1.10 × current sample) |
| everything else | unchanged | unchanged |

Profiles are linear (`graph_gamma` only applies to today's scaling). GKrellM's
memory chart plots swap I/O and its percentage monitors are fixed-scale, which
is why percent panels are fixed under both profiles. Switching profile, or
toggling `follow_theme_charts`, applies through `restyle()` on the existing
graphs, so history survives; a repeated apply never resets the scale state.

## Shared graph defaults

`config.toml` supports a `[graph_defaults]` section for graph geometry shared by
monitors. Per-panel `graph_height`, `graph_window`, and `graph_width` values
remain optional overrides. Existing panel values are preserved when loading
older configurations; removing an override makes that panel inherit the shared
default again. A height of `0` follows the active theme's chart height, and a
window of `0` leaves history-window selection automatic.

```toml
[graph_defaults]
graph_height = 0
graph_window = 0
graph_width = 80
```

Update intervals remain per-panel because CPU, sensors, battery, and other
monitors have different sampling costs and sensible cadences. Graph visibility
and label-row visibility also remain per-panel because they are layout choices,
not shared geometry defaults.

## GKrellM-style behavior (`config.toml`, all optional)

These keys live in the user's config, not in a theme. With none of them set,
every panel reads and renders exactly as before.

```toml
[bar]
follow_theme_charts = false   # opt into a theme's [graph] scale_profile

[[panel]]
type = "cpu"
text_format = "$T $u/$s/$n"   # GKrellM-style reading; unset = current text
bar_interval = 0.1            # update the krell independently of the chart
bar_ema_period = 3            # 2/(period+1) smoothing; 0/1 = raw
cpu_stack = true              # three-series user/sys/nice CPU chart
omit_nice = true              # exclude nice from the reading/bar total
warn_above = 80               # optional alert limits
alarm_above = 95
warn_below = 10
alarm_below = 5
```

`text_format` expands `$L` (label), `$H` (host) and, per kind, `$T` (percent,
total rate or uptime), `$u/$s/$n` (CPU user/sys/nice; memory/GPU `$u` is used
GB), `$m/$M` (used/total GB), `$r/$t` (net rx/tx bytes/s), `$r/$w` (disk
read/write bytes/s) and `$1/$5/$15` (uptime loads). Unknown tokens are kept
literally; `$$` emits a literal dollar.

`bar_interval`/`bar_ema_period` drive the GKrellM-style fast krell; without
`bar_interval` no extra timer exists. `cpu_stack` works on both the aggregate
CPU panel (`core < 0`) and per-core CPU panels, and turns on lazy user/sys/nice
sampling for that target; toggling it is a full rebuild and resets that chart's
history. `omit_nice` only affects that stacked reading/bar and applies in place.

Thresholds are panel-wide. High limits fire at or above the value, low limits
at or below it; alarm wins over warning, and warning/alarm use the theme's
`amber`/`red`. `0` means unset (no check), so set a row back to `0` to erase
its key. Supported kinds are `cpu`, `cores`, `memory`, `gpu`, `disk`, `net`
(combined rx+tx bytes/s), `sensors` (each row in its own units), `battery`,
`volume` and `brightness`. Checks run from each panel's existing reading — no
new timer, sampler, config read or network client is started; an edit reaches
the next sample without rebuilding the panel.

All these keys except a `cpu_stack` toggle apply on the light tiers; interval
edits retune the existing scheduler instead of rebuilding.

## `[meter]`

```toml
[meter]
style = "glossy"          # glossy | flat | krell | slider
track = "#ffffff"
track_opacity = 0.10
indicator = ""            # empty = use the series/palette colour
```

## Packs and image surfaces

```text
themes/<name>/theme.toml
themes/<name>/assets/...
```

```toml
[surfaces.bar]
image = "assets/bar.png"
mode = "nine-slice"       # tile | stretch | nine-slice
slice = 4                 # nine-slice corner/edge size in image pixels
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
frames = 32               # sprite sheet; frame follows the value
frame_axis = "horizontal" # horizontal (default) | vertical

[surfaces.net_leds]
image = "net/decal_net_leds.png"
mode = "stretch"
frames = 4                # rx_off, rx_on, tx_off, tx_on
frame_axis = "vertical"

[surfaces.frame_top]
image = "assets/frame-top.png"
mode = "nine-slice"
slice = 4                 # uniform corner/edge size in image pixels
# slice_left = 6          # per-edge overrides; an omitted edge uses `slice`
# slice_right = 2
# slice_top = 3
# slice_bottom = 1
thickness = 4             # painted strip extent; 0 = image extent

[surfaces.panel_cpu]
image = "assets/cpu-panel.png"

[surfaces.panel_icon_cpu]
image = "assets/cpu-icon.png"
mode = "stretch"
```

`mode` defaults to `nine-slice`, `slice` to `4`, `opacity` to `1.0`, `tint` to
`#000000`, `tint_opacity` to `0.0`, `frames` to `1`, `thickness` to `0` and
`frame_axis` to `horizontal`. `slice_left/right/top/bottom` override the uniform
`slice` per edge, so an asymmetric border keeps its corners unsmeared. A frame
strip reserves `thickness` pixels when non-zero and its image extent otherwise.
`frame_axis = "vertical"` slices frames top-to-bottom, as gkrellm krell sheets
do; horizontal sheets advance left-to-right.

Paths are relative to the pack and confined to it: absolute paths, `..` and
symlinks escaping the pack are rejected. A missing image, or an unsafe path,
falls back to the palette-painted look instead of failing the whole theme.

`[surfaces.bar]` paints behind the bar (clipped to the configured corner
radius). `[surfaces.panel]` paints behind panel contents; `[surfaces.panel_<kind>]`
provides a per-kind override (for example `panel_cpu`) before the generic panel
surface. `[surfaces.panel_icon_<kind>]` paints the panel's artwork while
preserving the image aspect ratio. Header/clock, cpu, cores, memory, gpu, disk,
net, sensors and top show it beside their heading, or with the clock, and hide
the slot without artwork; `show_icon = false` hides it. The remaining kinds
(uptime, keyboard, mail, weather, battery, volume, brightness) have no heading
slot and use the image in place of their inline glyph. A bar too narrow for
both the net rates and an icon drops the icon. `panel_border` paints a themed
border.
`[surfaces.chart]` replaces the chart background. `[surfaces.grid]` is a short
strip stretched across the full chart width and stamped at every grid row; GKrellM
caps its height at two pixels. Without it, grid rows use `[graph] grid_color` and
`[metrics] chart_grid_width` as solid lines. `[surfaces.meter_track]` and
`[surfaces.meter_indicator]` back level meters; slider indicators move across the
track and multi-frame sheets select a frame from the value (`CoresMeter` keeps
its vertical fill behaviour). `[surfaces.net_leds]` paints RX/TX indicator
frames on the net panel, positioned by the `[metrics] *_led_*` keys; a negative
x anchors the LED to the right edge. Net panels can also draw LEDs without
artwork via the per-panel `net_leds` config key (`auto` uses the image decal
when present, `off` hides, `painted` draws palette dots). `[surfaces.frame_top]`, `frame_bottom`, `frame_left`
and `frame_right` paint image strips around the panel stack and reserve matching
layout margins. The names describe a vertical bar; a horizontal bar transposes
them, so `frame_top` leads on the left and `frame_left` runs along the top.
`[surfaces.top]` is a separate leading banner with optional `height` and
`keep_aspect`; it collapses when the bar is too short (vertical) or too thin
(horizontal) to fit it without squeezing panel contents.

Surface, metric, palette and font changes apply with `restyle()`, keeping graph
history. Artwork files are cached: after editing an image, restart the bar (or
reselect the theme).

## Importing krellix themes

The Theme tab has **Import krellix theme…**. It reads a krellix directory's
`theme.json` (≤ 256 KiB) and copies only the artwork the mapped surfaces
reference into `~/.config/xerotop-qt/themes/<name>/`, then writes a native
`theme.toml`. The import asks for the destination name, prefilled with the
sanitized `name` from `theme.json`, falling back to the krellix directory name
when the JSON name is absent or reserved.

- The import is one-way and read-only on the source. It is not a krellix
  runtime and does not promise pixel-identical results.
- A name collision asks for another name; an existing theme is never
  overwritten. A failed import removes the partial pack.
- Mapped: `colors` (including `text_styles` text colours, per-colour alpha,
  panel border, clock colour and text meter background), `fonts` (points
  converted to pixels at `×4/3`, both role weights and the clock weight),
  `metrics` (starting from krellix's defaults, meters slimmed to two thirds of
  `krell_height`), flat `images` (`panel_bg`, `chart_bg`, `krell_track`,
  `krell` with frames, supported `panel_icon_*` and `frame_top/bottom/left/right`),
  `surfaces.panel_bg`, `surfaces.panel_bg_<kind>`, `surfaces.panel_bg_top` and
  `surfaces.chart_bg`. `metrics.top_strip_height` and
  `top_strip_keep_aspect` size the banner; like krellix, a `panel_bg_top`
  without a positive height draws nothing.
  Per-panel surfaces and icons fall back to the generic panel surface and Nerd
  Font glyph. Imported level meters use the moving-notch `slider` style; packs
  imported before that change keep their stored style until they are re-imported.
  The chart fill opacity follows krellix's `110/255`.
- Gradient colours are approximated by an area-weighted average of their stops.
- Ignored and reported in the status line as not imported: overlays, unsupported
  surfaces, images and frame edges, plugin-only panel kinds/icons, network-only
  krell colours, unsupported accent/chart shadows, approximated gradient colours
  and `animation.json`.
- Imported features that may not show are reported as a separate note: the
  banner collapses when the configured bar is too small for it.

## Importing gkrellm themes

The Theme tab also has **Import gkrellm theme…**. It reads a gkrellm theme
directory (its `gkrellmrc` plus the images it references), resolves the
`StyleChart` / `StylePanel` / `StyleMeter` table against gkrellm's built-in base
theme, and writes a native pack under `~/.config/xerotop-qt/themes/<name>/`.
Only the active `gkrellmrc` and the `gkrellmrc_N` alternatives selected by
`theme_alternatives` are read; backups such as `gkrellmrc.old` and `gkrellmrc~`
(and backup image artifacts) are ignored. The picker starts at the first of
`~/.gkrellm2/themes`, `~/.themes`,
`/usr/local/share/gkrellm2/themes`, `/usr/share/gkrellm2/themes` or
`/usr/share/themes` that exists.

- The import is one-way and read-only on the source. It is not a gkrellm runtime
  and does not promise pixel-identical results.
- An existing name asks for another; a failed import removes the partial pack.
  Only the artwork the mapped surfaces reference is copied, with its monitor
  subdirectories intact. The `author` line becomes the pack's `author`, and
  small non-executable `README*`, `COPYING*`, `LICENSE*` and `*.txt` files at the
  source root are copied into the pack's `credits/` directory. Files over 64 KB
  or with any execute bit are skipped.
- The importer offers `chart_width_ref` plus the frame widths and panel margins
  as a suggested bar thickness with **Yes** / **No**. It never changes
  `bar.thickness` without an explicit Yes, and notes `allow_scaling = false`
  in the prompt when the art does not scale.
- Mapped: text colours and shadows; `StyleChart` text colours into
  `chart_text` / `chart_text_alt` and global `StylePanel` / `StyleMeter`
  `label_position` / `label_yoff` into `heading_position` / `heading_yoff`,
  with `StyleChart *.label_position` as a fallback when the theme writes no
  panel/meter position; readings move onto charts through
  `chart_text_overlay = true` unless a panel sets `overlay_text` explicitly;
  0.x `label_color` / `meter_color` / `alt1_color` (then `alt2_color`) /
  `time_color` fill those roles only where the theme writes no modern `Style*`
  text colour for them; `label_draw_effect` / `label_shadow_color`, `meter_*`
  and `time_*` fill the existing text-shadow roles only where the theme writes
  no modern shadow for that role. These old keys may also arrive as matching
  `set_string` hooks. `chart_in_color` / `chart_out_color` map to the
  green/cyan and amber/red series, with violet as their blend;
  `cpu_nice_color` (also as a `set_string` hook) or a readable
  `cpu/nice.png` overrides violet because that is xerotop's CPU nice series.
  For those two chart colours only, when the scalars are missing, the colour is
  sampled from `data_in` / `data_out`
  textures (falling back to GKrellM's base defaults) and the textures are
  imported as tiled chart fills; the bar background sampled from `bg_panel`
  (unless that art is more than half transparent), the graph background from
  `bg_chart`, and `bg_grid` as `[surfaces.grid]` with its sampled colour kept as
  the missing-art fallback, plus `bg_grid_mode` as `[graph] grid_top_bottom`;
  the four frame strips
  with their per-edge borders and thickness; the generic panel and chart art;
  per-monitor panel art (chart art from `<kind>/bg_panel`, meter art from
  `<kind>/bg_meter` then `<kind>/bg_panel`); and krells with their
  `krell_depth` frames, vertical orientation and bar-mode expand styles.
  A missing per-monitor panel/meter/krell slot resolves to the root `*` list
  head, then to GKrellM's compiled-in base art; the global CPU bar prefers
  `cpu/krell`, then root `krell_panel`, then the base panel krell, while
  `krell_meter` stays on meter panels, `krell_slider` on volume and
  `mail/krell_mail` on mail. `net/decal_net_leds` becomes
  `[surfaces.net_leds]` with four vertical frames and `rx_led_x/y` /
  `tx_led_x/y` become the matching `[metrics]` keys.
  `theme_alternatives` are imported as separate selectable packs
  (`<name>`, `<name>-1..N`). Each alternative applies `gkrellmrc_<N>` as an
  overlay on top of the base `gkrellmrc` (matching GKrellM's base+alt parse
  order), and uses `*_<N>` assets when present, otherwise the base asset.
  Alternatives carry `variant_of`/`variant_label` metadata so the prefs show
  one base theme with a Variant picker.
- Fallbacks follow GKrellM's own split. Base art with a compiled-in XPM (the
  frames, `bg_chart`, `bg_grid`, `bg_panel`, `bg_meter`, `krell_panel`,
  `krell_meter`, `krell_slider`, `mail/krell_mail` and the net LED decal) is
  inherited by every import; a theme's own image always wins. Default-theme
  only art (`data_in*`, `data_out*`, `bg_separator`, buttons, spacers, caps,
  per-monitor `bg_panel` variants, `bg_volt`, `nice*`, plugin art and
  `gkrellmrc*`) is **not** inherited by a custom theme. Inherited art is
  copied into the pack so the result stays self-contained, and the status line
  lists it as `default gkrellm art: ...`.
- A horizontal bar transposes the frame strips: gkrellm's `frame_left` and
  `frame_right` become the top and bottom rails, and `frame_top` / `frame_bottom`
  become the end caps.
- `chart_in_color_grid` / `chart_out_color_grid` (or sampled `data_in_grid` /
  `data_out_grid` art) become `[graph] in_grid_color` / `out_grid_color`, used
  where a trace crosses a grid line. The grid-crossing textures themselves are
  not reproduced; the trace still uses the tiled fill or solid colour.
- Data textures and krell artwork are mapped; the remaining gaps are reported
  in the status line: fonts and `font/` directories, separators, theme-owned
  decals, buttons, spacers, cap images, krell placement/hotspots and margin
  overrides, full krell-slider layout beyond bar-mode, per-monitor chart art,
  per-monitor label placement, `cpu_nice_grid_color` / `nice_grid.png`,
  per-area frame borders and overlaps, `chart_width_min` / `chart_width_max`
  and `chart_text_no_fill` (`chart_width_ref` is still used for the thickness
  suggestion), animation and mail frame timing, plugin monitors, scaling and
  layout policy, and `set_*` hooks other than the mapped colour/shadow keys.
  Compiled-in decals still fill their GKrellM slots even though xerotop has no
  surface for them.
- `transparency = 2` keeps the art at full opacity, its own alpha showing
  through, as gkrellm draws it. `1` (or any other non-zero value) drops that
  area's art.

## Importing settings

The General tab's settings-import buttons read a krellix settings file or a
GKrellM `user-config` without modifying either. The dialog shows one checkbox
per group; nothing is written until **Apply selected**, and edits go through
the prefs document so surrounding config comments survive.

| Group | Source | Destination |
| --- | --- | --- |
| Panel list and order | krellix `monitors/order` / per-monitor sections; GKrellM monitor enables | Only known 1:1 kinds; per-device and plugin monitors are reported as skipped |
| Bar size and placement | krellix `window`/`appearance`; GKrellM position and `chart_width` | `bar.x`/`y`/`floating` and `bar.thickness`; the edge policy is untouched |
| Per-panel intervals | krellix `update/interval_ms`; GKrellM `update_HZ` | Existing panels' `interval` via the light scheduler refresh |
| Thresholds / alerts | krellix `monitors/cpu` and `monitors/sensors`; GKrellM `alert_config limits` | First panel of each supported kind, with panel-wide limits |

Panel order is unchecked by default because it replaces panel blocks (and
their comments) and forces a full rebuild. Thresholds are also unchecked by
default; placement and intervals are checked when values are found. GKrellM
limits are divided by `float_factor` (default `1000`; sensor lines may use
`gkrellm_float_factor`), and `alert_config values` high/low flags decide which
of the four limits are imported. Legacy `alertconfig` lines are accepted.
`meminfo swap` has no threshold panel and is reported as skipped; extra
per-interface/per-sensor limits collapse to the first panel of that kind.
Krellix stores only CPU percent and sensor temperature upper limits, so its
low limits stay unset. Skipped items are listed in the dialog and status line.

## Prefs controls

The Theme tab edits the active theme document live: font family and sizes,
label/value/clock weight, clock colour, the palette swatches, appearance metrics
(padding/spacing, meter and chart height, grid lines/width, icon width, panel
border width, colour and opacity), chart grid colour, opacity, line width and
fill opacity, and meter style (including slider), track colour/opacity and indicator colour.
**Save theme** writes the preset; **Save + panel colours** also bundles sensor
colours and header buttons. A theme's `author` credit, when present, is shown
above the font controls.

The Panels detail page exposes the optional config-side behavior above: chart
scale override, stacked CPU and `omit_nice`, `text_format`, the fast krell
interval/EMA, and alert thresholds on supported kinds. Threshold fields show
`0` for unset and erase their keys when set back to `0`; they take effect on
the panel's next update without a rebuild.

### Text shadows

Optional paint-only shadows can be set for label, value, and clock text roles:

```toml
[text_shadows.label]
color = "#80000000" # alpha is preserved
x = 1
y = 1

[text_shadows.value]
color = "#80000000"
x = 1
y = 1
```

Offsets are pixels. Omit a role to keep its text unshadowed. The renderer draws
the shadow directly in the label paint pass rather than allocating a graphics
effect per label.

Colours are `#AARRGGBB`, so `#80000000` is a half-transparent black. Note that
krellix writes its shadows as `#000000aa`, which both applications parse as
alpha 0, so imported shadows from the bundled corpus are intentionally
transparent; author the alpha first when copying one by hand.
