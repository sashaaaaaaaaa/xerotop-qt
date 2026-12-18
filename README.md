# xerotop-qt

<img src="www/screenshot.png" align="right" width="190" alt="xerotop-qt bar: clock, CPU/MEM/GPU/DISK/NET graphs, sensors, uptime + load, weather, keyboard LEDs, volume/brightness, top processes, taskbar and tray">

A **gkrellm-style, battery-conscious system monitor** for Wayland (wlroots /
layer-shell), in C++ + Qt6. It is a fork of
[xerotop](https://github.com/LXXero/xerotop) — the original Rust + GTK4
implementation — rewritten as one process. A vertical (or horizontal) stack of
live meters — CPU (overall + per-core), memory, GPU, disk, network, temps/fans,
battery, volume, brightness, a top process list, uptime, keyboard LEDs, weather,
and maildir counts — plus a real **taskbar** and **system tray with cascading
menus**, all in **one process** with **zero polling subprocesses**. The bar and
its Qt6 Widgets preferences window share that process: `xerotop-qt --prefs` (or
the bar's context menu) opens the settings dialog, which applies edits live
in-process.

It's also the successor to an [ewwii](https://github.com/Ewwii-sh/ewwii)-based
bar that spawned ~600 shell processes per second to poll metrics. xerotop-qt
reads `/proc`, `/sys`, ALSA and statvfs natively and redraws only on new data.

## Design principles

- **Battery-first.** One central scheduler, one 250ms timer. Each panel updates
  at its own (possibly fractional) interval; on battery every interval is
  stretched by a configurable multiplier. With `smooth = false` (stepped graphs)
  there are no extra wakeups — graphs redraw only when a new sample arrives. The
  default `smooth = true` adds continuous scrolling, which redraws per frame
  while visible; flip it off for minimal wakeups.
- **Worse-is-better.** Smallest thing that genuinely works, then iterate.
- **Single process.** Metrics, taskbar via wlr-foreign-toplevel, tray via
  StatusNotifier, and the preferences window all live in-process — no IPC, no
  control sockets, no helper daemons. (Each Wayland/D-Bus protocol gets its own
  thread; snapshots stream to the UI over channels.)
- **Configure by prefs, not a config language.** Plain, stable TOML. The format
  is boring on purpose and will not be rug-pulled.
- **Orientation-agnostic.** Vertical and horizontal bars share one layout model;
  multiple bars are a planned extension. v1 ships the vertical bar.

## Status — feature-complete vs. the bar it replaces

Working:

- **layer-shell bar** anchorable to any edge, or free-floating; configurable
  thickness, length (full or fixed px + alignment), stacking layer
  (top/bottom/overlay/background), monitor, and opacity. Free-floating bars are
  sized to their contents and move when their background is dragged (the
  context menu toggles the mode; `edge` picks the orientation). Graphs use
  ewwii-style dynamic `min..max` autoscaling.
- meter panels: **CPU**, **CORES** (per-core mini bars), **MEM**, **GPU**,
  **DISK** (usage bar + read/write graphs), **NET**. Each metric panel has a
  per-panel "show label" toggle, so e.g. `cores` can sit under `cpu` headerless.
- **SENSORS** (`sensors`, formerly `temp`): fully configurable — pick any hwmon
  temp/fan/voltage from a list, label/color/reorder each, plus an optional
  averaged row (bar + trend + value)
- **battery / volume / brightness** as icon + rounded level bar + value, with
  **scroll/click control** (volume via ALSA, brightness via `brightnessctl`,
  right-click volume opens a configurable mixer)
- **TOP** process list (configurable count), **UPTIME** (optional 1/5/15-min
  load averages), **keyboard LEDs** (caps/num/scroll),
  **WEATHER** (wttr.in, no API key — compact icon + temp, full report on hover)
- **MAIL**: maildir unread/total (envelope + count, yellow when unread); counts
  off-thread, hides where there's no maildir, click runs a configured command
- **header**: a styled clock + date with **4 configurable icon slots** (left/right
  of both the time and date), each a custom glyph + command + color (`@menu`
  opens the power menu). At narrow thicknesses (down to ~100 px) the header
  switches to a two-row layout, moves power/lock into a right-side gutter and
  shrinks the clock only as needed, so a thin bar stays readable.
- **tasks** (`tasks`): open windows via wlr-foreign-toplevel — app icons, focus
  highlight, minimized = grayed/italic, left-click activate, right-click minimize.
  Two layouts: icon+title rows, or an `icons_only` dock-style grid (titles on
  hover) with configurable icons-per-row + icon size
- **system tray** (`tray`): StatusNotifier host — themed/pixmap icons,
  left-click activate, right-click **cascading D-Bus menu** with hover submenus
  and full `AboutToShow` support; menu item ids are resolved by path from the
  freshest layout so apps that renumber mid-open (nm-applet, …) don't misfire
- **live preferences GUI** — right-click any dead space on the bar
  (gkrellm-style) for Preferences/Quit, or run `xerotop-qt --prefs`. A Qt6
  window that follows the system Qt style (qt6ct, Kvantum, KDE/Breeze, …), with
  four tabs: **General** (bar geometry + power), **Theme**, **Layout** (which
  panels, drag to reorder), and **Panels** (a master-detail pane — pick a panel
  on the left, configure it on the right: interval, graph + label toggles,
  sensors, weather, mail, tray, header icons + commands, volume mixer). Every
  control applies instantly in the same process.
- **themes** — colors + font tiers (small/normal/large) are data, not baked CSS.
  The built-in `default` reproduces the dark look. A theme can also carry
  `[metrics]`, `[graph]` and `[meter]` tables for spacing, chart grid/line
  style, and glossy/flat/krell/slider level meters. The Theme tab edits all of it live:
  fonts, palette, panel padding/spacing, meter and chart height, grid
  colour/lines/width, icon width, panel border, and meter style (including slider), track and
  indicator colours. It has two save buttons: **Save theme** (palette + fonts)
  and **Save + panel colors** (also bundles the current sensor colors + header
  buttons); both write `~/.config/xerotop-qt/themes/<name>.toml`. Loading a
  theme that carries panel colors applies them, so a theme can capture a full
  look, not just the palette. A theme may instead be a directory pack
  (`themes/<name>/theme.toml` plus `assets/`) with image surfaces for the bar,
  panels, charts and meter track/indicator; packs resolve from the config dir
  and the XDG data dirs, and the Theme tab shows them read-only for artwork.
  **Delete…** removes a user theme (preset file or pack directory) after a
  confirmation; the built-in and system themes cannot be deleted.
  **Import krellix theme…** copies a krellix directory (`theme.json` plus
  referenced artwork) into a native pack; it asks for a name prefilled with the
  `name` from `theme.json` (or the directory name as a fallback), and reports
  any krellix features it could not map.
  **Import gkrellm theme…** does the same for a gkrellm theme directory
  (`gkrellmrc` plus referenced artwork).
  Full schema and resolution order: [`docs/themes.md`](docs/themes.md).

Planned (see `TODO.md`): MPRIS now-playing / network-info panels,
occlusion-aware pausing, multiple bars, horizontal polish.

## Build & run

```sh
make build       # the single xerotop-qt binary (CMake, Release)
./build/cpp/app/xerotop-qt

make run         # build + run in the foreground
make restart     # build + hot-swap the running bar
```

`make install` installs the binary, desktop entries, icon and license through
CMake (`DESTDIR`/`PREFIX` aware); `make link` symlinks the dev binary into
`~/.local/bin` so a rebuild updates `xerotop-qt` directly.

On Slackware, `packaging/slackware/` contains a SlackBuild that packages the
checkout it lives in (no source tarball or `.info` needed):

```sh
cd packaging/slackware
./xerotop-qt.SlackBuild
sudo installpkg /tmp/xerotop-qt-*.tgz
```

Requires Qt ≥ 6.5 (Widgets, DBus, Network), LayerShellQt, ALSA, Wayland client
and xcb development files, and a **Nerd Font** for the glyphs — the default
theme uses *FiraCode Nerd Font Mono* (`ttf-firacode-nerd`); without one the
clock/sensor/weather/etc. icons render as tofu boxes. For tray/taskbar/brightness
also: a StatusNotifier-capable session, the foreign-toplevel protocol, and
`brightnessctl` on `PATH`.

## Configuration

Most people won't touch the file — right-click the bar (or `xerotop-qt --prefs`)
and use the GUI: pick a panel on the left, configure it on the right, everything
applies live.

![Panels preferences — master-detail per-panel config](www/panelprefs.png)

First run writes `~/.config/xerotop-qt/config.toml`; an existing
`~/.config/xerotop/` tree is copied over once on first launch (the old
directory is then no longer read). The equivalent under the hood:

```toml
theme = "default"   # built-in, a name under ~/.config/xerotop-qt/themes/<name>.toml, or a pack

[bar]
edge = "right"      # left | right | top | bottom  (left/right = vertical)
thickness = 150     # px: width for vertical bars, height for horizontal
length = "full"     # "full" to fill the edge, or a pixel count (e.g. 600)
align = "center"    # start | center | end  (where a fixed-length bar sits)
layer = "top"       # top | bottom | background | overlay (bottom = windows over bar)
monitor = "auto"    # output name, or "auto"
reverse = false     # reverse panel order (handy on horizontal bars: clock at the end)
smooth = true       # continuous graph scrolling on AC; false = stepped (less battery)
smooth_battery = false  # smooth scrolling on battery too (default off = fewer wakeups)
graph_gamma = 1.0   # graph spikiness; 1.0 = linear (ewwii), >1 sharper peaks
meter_thickness = 7 # px thickness of the level bars (bat/vol/bri/disk/fans)
opacity = 0.88      # background opacity: 0.0 transparent .. 1.0 opaque
floating = false    # true = free-floating bar; drag it anywhere (edge = orientation)
x = 0               # top-left within the monitor while floating
y = 0

[graph_defaults]
# Shared graph defaults; individual [[panel]] values override these.
graph_height = 0       # px; 0 follows the active theme's chart height
graph_window = 0       # seconds; 0 lets each graph choose automatically
graph_width = 80       # px; used for horizontal bars

[power]
battery_interval_multiplier = 2.0   # on battery, multiply every interval by this

[tray]
columns = 8         # max tray icons per row
icon_size = 18

[weather]
location = ""       # city / "lat,lon"; blank = auto by IP
units = "auto"      # auto | c | f
interval_min = 30

[mail]
dir = ""                       # maildir root (has new/ + cur/); blank = ~/.maildir
command = "xfce4-terminal -e mutt"  # run on click
interval_s = 15

[actions]                           # logout/reboot/shutdown power the @menu popover
lock = "loginctl lock-session"
mixer = "pavucontrol"               # right-click the volume meter
# logout / reboot / shutdown ...

# Sensors and header icons are managed in the GUI (the Panels tab's per-panel
# detail); they write [[sensor]] and [[header_button]] entries here.

[[panel]]                           # panels render in order (top→bottom / left→right)
type = "header"
time_format = "%I:%M %p"            # 12-hour; "%H:%M" for 24-hour
date_format = "%a %d %b"
[[panel]]
type = "cpu"
interval = 2                        # chart seconds; may be fractional (0.5 = 2/sec)
# bar_interval = 0.1                # optional GKrellM-style fast bar (reading/chart keep interval)
# bar_ema_period = 3                # krell EMA weight 2/(period+1); 0/1 = raw
graph = true
show_label = true                   # false = drop the "CPU" header row
# graph_height = 30                 # optional per-panel override of graph_defaults.graph_height
# graph_window = 60                 # optional per-panel override of graph_defaults.graph_window
# graph_width = 100                 # optional per-panel override of graph_defaults.graph_width
# ... cores, memory, gpu, disk, net, sensors, weather, mail, uptime, keyboard,
#     battery, volume, brightness, top, tasks, tray
# uptime: show_icon = true          # false = hide the glyph, centre the reading
#         show_load = false         # add 1 / 5 / 15 min load averages
# gpu: overlay_text = true          # draw the VRAM reading over the graph
# disk: overlay_text = true         # draw the R/W reading over the lower graph
```

## Architecture

| Directory | Role |
|---|---|
| `cpp/common/` | shared TOML schema + defaults, theme resolution, palette, panel kinds, sensor/header tables, config merge, live-apply tier classifier |
| `cpp/bar/` | layer-shell window, panel builders, native metric samplers, taskbar/tray hosts, scheduler and CSS generation |
| `cpp/bar/panels/` | one builder per panel kind (header, metrics, sensors, mail/weather, taskbar, tray) |
| `cpp/bar/platform/` | Wayland/D-Bus hosts: taskbar, tray, icons, power, automatic theme switch |
| `cpp/prefs/` | Qt6 Widgets preferences app (General / Theme / Layout / Panels) using the bar's `BarController` in-process |
| `cpp/app/` | `main.cpp` bootstrap, `--prefs` activation and the single-instance socket |

## Fork of xerotop

xerotop-qt is a fork of [xerotop](https://github.com/LXXero/xerotop), the
original Rust + GTK4 bar. This fork replaces the implementation with C++ + Qt6
and ships one binary named `xerotop-qt`, keeping the existing config and theme
schema. There are no compatibility aliases or legacy desktop entries; an
existing `~/.config/xerotop/` tree is imported once into
`~/.config/xerotop-qt/`.

## License

[GPL-3.0-or-later](LICENSE) — © xero (github.com/LXXero).
