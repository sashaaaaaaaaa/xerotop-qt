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
writing a theme that references missing files.

## Base schema

Every field is optional; values equal to the defaults below are omitted when a
theme is written back.

| Key | Default | Meaning |
| --- | --- | --- |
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
```

A non-zero `[bar] meter_thickness` still wins over `meter_height`. A panel's
`graph_height` / `graph_width` still wins over `chart_height`.

## `[graph]`

```toml
[graph]
grid_color = "#667788"
grid_opacity = 0.18
line_width = 1
fill_opacity = 0.35
```

## `[meter]`

```toml
[meter]
style = "glossy"          # glossy | flat | krell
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

[surfaces.meter_track]
image = "assets/track.png"
mode = "tile"

[surfaces.meter_indicator]
image = "assets/krell.png"
mode = "stretch"
frames = 32               # horizontal sprite sheet; frame follows the value
```

`mode` defaults to `nine-slice`, `slice` to `4`, `opacity` to `1.0`, `tint` to
`#000000`, `tint_opacity` to `0.0`, and `frames` to `1`.

Paths are relative to the pack and confined to it: absolute paths, `..` and
symlinks escaping the pack are rejected. A missing image, or an unsafe path,
falls back to the palette-painted look instead of failing the whole theme.

`[surfaces.bar]` paints behind the bar (clipped to the configured corner
radius). `[surfaces.panel]` paints behind panel contents; `panel_border` paints
a themed border. `[surfaces.chart]` replaces the chart background.
`[surfaces.meter_track]` and `[surfaces.meter_indicator]` back level meters; a
multi-frame indicator sheet is sliced horizontally and the frame follows the
value (`CoresMeter` stays palette-painted).

Surface, metric, palette and font changes apply with `restyle()`, keeping graph
history. Artwork files are cached: after editing an image, restart the bar (or
reselect the theme).

## Importing krellix themes

The Theme tab has **Import krellix theme…**. It reads a krellix directory's
`theme.json` (≤ 256 KiB) and copies only the artwork the mapped surfaces
reference into `~/.config/xerotop-qt/themes/<name>/`, then writes a native
`theme.toml`.

- The import is one-way and read-only on the source. It is not a krellix
  runtime and does not promise pixel-identical results.
- A name collision asks for another name; an existing theme is never
  overwritten. A failed import removes the partial pack.
- Mapped: `colors` (including `text_styles` text colours, per-colour alpha,
  panel border, clock colour and text meter background), `fonts` (points
  converted to pixels at `×4/3`, both role weights and the clock weight),
  `metrics` (starting from krellix's defaults, meters slimmed to two thirds of
  `krell_height`), flat `images` (`panel_bg`, `chart_bg`, `krell_track`,
  `krell` with frames), `surfaces.panel_bg` and `surfaces.chart_bg`. The chart
  fill opacity follows krellix's `110/255`.
- Gradient colours are approximated by an area-weighted average of their stops.
- Ignored and reported in the status line: per-panel surfaces and overlays,
  top banner, frame strips, panel icons, network-only krell colours, text
  shadows, and `animation.json`.

**gkrellm theme directories are not parsed.** There is no gkrellm importer;
krellix is the only supported source format.

## Prefs controls

The Theme tab edits the active theme document live: font family and sizes,
label/value/clock weight, clock colour, the palette swatches, appearance metrics
(padding/spacing, meter and chart height, grid lines/width, icon width, panel
border width, colour and opacity), chart grid colour, opacity, line width and
fill opacity, and meter style, track colour/opacity and indicator colour.
**Save theme** writes the preset; **Save + panel colours** also bundles sensor
colours and header buttons.
