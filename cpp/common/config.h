// Declarative TOML config, ported from the Rust common crate. The TOML schema
// is unchanged: field names, aliases, defaults and tolerant parsing all match
// `crates/xerotop-common/src/config.rs`.
//
// Parsing is split into strict and lenient modes. Strict mode is what Save uses
// (a wrong field type rejects the document); lenient mode is what load uses
// (only the incompatible field falls back to its default, so a stale config
// never loses the user's panels).

#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <toml.hpp>

namespace xerotop {

enum class Edge { Left, Right, Top, Bottom };
enum class KernelFormat { OsFull, OsShort, OsOnly, Full, Short };
enum class TextColor { Muted, Label, Value };
enum class FontSize { Small, Medium, Large };
enum class CornerMode { Uniform, OppositeEdges, EdgeAware };
/// Placement of a reading drawn over a chart. `Auto` keeps the historical
/// role-dependent placement; the other values select an explicit corner.
enum class OverlayTextCorner {
    Auto,
    TopLeft,
    TopCenter,
    TopRight,
    BottomLeft,
    BottomCenter,
    BottomRight,
};
/// How a net panel shows RX/TX activity indicators.
enum class NetLedMode {
    Auto, // image decal when the theme provides one
    Off,  // never show indicators
    Dots, // palette-drawn round lamps (no image required)
    Rect, // palette-drawn rectangular lamps (no image required)
};
enum class Align { Start, Center, End };
enum class Layer { Background, Bottom, Top, Overlay };
/// Optional source-app chart behavior. Inert until the user opts in; `current`
/// explicitly overrides a theme profile for one panel.
enum class ScaleProfile { Current, Gkrellm, Krellix };

/// Long-axis size: stretch to fill the monitor edge, or a fixed pixel count.
struct BarLength {
    bool full = true;
    int px = 0;

    static BarLength fullLength() { return BarLength{true, 0}; }
    static BarLength pixels(int value) { return BarLength{false, value}; }

    bool operator==(const BarLength &) const = default;
};

struct BarConfig {
    Edge edge = Edge::Right;
    int thickness = 150;
    BarLength length;
    Align align = Align::Center;
    Layer layer = Layer::Top;
    std::string monitor = "auto";
    bool smooth = true;
    bool smoothBattery = false;
    int meterThickness = 7;
    double graphGamma = 1.0;
    double opacity = 0.88;
    bool reverse = false;
    int cornerRadius = 0;
    CornerMode cornerMode = CornerMode::Uniform;
    /// Free-floating mode: the bar is sized to its content and sits at (x, y)
    /// instead of filling a monitor edge. `edge` still selects the panel
    /// orientation (top/bottom = horizontal, left/right = vertical).
    bool floating = false;
    int x = 0; ///< top-left within the target monitor while floating
    int y = 0;
    /// Opt in to a theme's `[graph] scale_profile`. Unset keeps today's charts.
    std::optional<bool> followThemeCharts;

    bool operator==(const BarConfig &) const = default;
};

struct PowerConfig {
    double batteryIntervalMultiplier = 2.0;

    bool operator==(const PowerConfig &) const = default;
};

struct TrayConfig {
    int columns = 8;
    int iconSize = 18;

    bool operator==(const TrayConfig &) const = default;
};

/// One sensor shown in the TEMP panel, identified by hwmon chip name + input.
struct TempSensor {
    std::string chip;
    std::string input;
    std::string label;   // empty -> derived from the chip/hwmon label
    std::string color;   // empty -> a palette default
    double fanMax = 0.0; // fan rows only; 0 -> FAN_MAX_RPM

    bool operator==(const TempSensor &) const = default;
};

struct TempConfig {
    /// TOML key is `sensor` (the Rust field is renamed).
    std::vector<TempSensor> sensors;

    bool operator==(const TempConfig &) const = default;
};

struct WeatherConfig {
    std::string location;
    std::string units = "auto";
    double intervalMin = 30.0;
    bool showCondition = false;

    bool operator==(const WeatherConfig &) const = default;
};

enum class HeaderSlot { TimeLeft, TimeRight, DateLeft, DateRight };

struct HeaderButton {
    HeaderSlot slot = HeaderSlot::TimeLeft;
    std::string icon;
    std::string command;
    std::string color; // empty -> default header/accent color

    bool operator==(const HeaderButton &) const = default;
};

struct Actions {
    std::string lock = "loginctl lock-session";
    std::string logout = "loginctl terminate-session \"$XDG_SESSION_ID\"";
    std::string reboot = "systemctl reboot";
    std::string shutdown = "systemctl poweroff";
    std::string mixer = "pavucontrol";

    bool operator==(const Actions &) const = default;
};

struct PanelConfig {
    std::string kind; // TOML key is `type`

    double interval = 1.0;
    /// Optional GKrellM-style fast CPU bar: the bar refreshes at this interval
    /// (seconds, may be fractional) with an EMA-smoothed krell, while the
    /// reading and chart keep `interval`. Unset keeps the current shared-cadence
    /// behavior, where bar, reading and chart all use `interval`.
    /// Currently only the `cpu` panel kind uses it.
    std::optional<double> barInterval;
    /// EMA period for the optional fast bar (weight = 2 / (period + 1)).
    /// Unset or <= 1 means no smoothing.
    std::optional<int> barEmaPeriod;

    // Opt-in GKrellM/krellix behavior. Every field is optional: unset means the
    // current xerotop behavior and no materialized key in config.toml.
    /// Per-panel chart scale override; wins over the theme profile.
    std::optional<ScaleProfile> graphScale;
    /// Optional numeric ceiling for imported chart configs; <= 0 means unset.
    std::optional<double> graphScaleMax;
    /// GKrellM "Number of Grids": 0/auto, 1..5 fixed. Inert without a profile.
    std::optional<int> graphFixedGrids;
    /// CPU only: build a stacked user/sys/nice chart instead of CpuCores.
    /// Changing this rebuilds the panel and drops its graph history.
    std::optional<bool> cpuStack;
    /// Read only when `cpuStack` is on: hide nice time.
    std::optional<bool> omitNice;
    /// GKrellM-style reading format; unset keeps the current fixed reading.
    std::optional<std::string> textFormat;
    /// Alert thresholds; unset means no checks and no alert state.
    std::optional<double> warnAbove;
    std::optional<double> alarmAbove;
    std::optional<double> warnBelow;
    std::optional<double> alarmBelow;

    bool graph = true;
    bool showCapacity = true;
    bool showDiskTotal = false;
    int core = -1;
    bool showHostname = false;
    bool shortHostname = false;
    bool showKernel = false;
    bool hostAboveClock = false;
    FontSize hostnameFont = FontSize::Small;
    FontSize kernelFont = FontSize::Small;
    KernelFormat kernelFormat = KernelFormat::OsFull;
    TextColor hostnameColor = TextColor::Muted;
    TextColor kernelColor = TextColor::Muted;
    bool showLabel = true;
    /// GPU/disk only: draw the secondary reading (VRAM usage or the R/W rate)
    /// over the graph instead of below it. Unset keeps it below the graph.
    std::optional<bool> overlayText;
    /// Where an overlaid reading sits on its chart. Unset inherits the theme;
    /// `Auto` explicitly restores the historical role-dependent placement.
    std::optional<OverlayTextCorner> overlayTextCorner;
    /// Net only: RX/TX traffic indicator mode. Unset keeps the historical
    /// theme-image behavior.
    std::optional<NetLedMode> netLeds;
    /// Uptime only: hide the glyph and centre the value. Unset keeps the icon.
    std::optional<bool> showIcon;
    /// CPU only: show a horizontal usage bar below the graph. Unset keeps it off.
    std::optional<bool> showBar;
    std::optional<int> graphHeight;
    std::optional<double> graphWindow;
    std::optional<int> graphWidth;
    std::optional<std::size_t> count;
    bool showLoad = false;
    std::optional<double> scrollStep;
    std::optional<std::string> timeFormat;
    std::optional<std::string> dateFormat;
    std::optional<bool> humanReadable;
    bool iconsOnly = false;
    std::optional<int> columns;
    std::optional<int> iconSize;

    bool operator==(const PanelConfig &) const = default;
};

struct MailConfig {
    std::string dir;
    std::string command = "xfce4-terminal -e mutt";
    double intervalS = 15.0;

    bool operator==(const MailConfig &) const = default;
};

struct FontConfig {
    std::optional<int> small;
    std::optional<int> normal;
    std::optional<int> large;

    bool operator==(const FontConfig &) const = default;
};

struct ThemeSwitcher {
    bool autoSwitch = false;
    std::string light = "default";
    std::string dark = "default";

    bool operator==(const ThemeSwitcher &) const = default;
};

/// Shared fallback geometry for history graphs. A panel's optional graph_*
/// values override these defaults without changing legacy per-panel values.
struct MonitoringDefaults {
    int graphHeight = 0; // 0 follows the active theme
    double graphWindow = 0.0; // 0 lets the graph choose its history window
    int graphWidth = 80;

    bool operator==(const MonitoringDefaults &) const = default;
};

struct Config {
    std::string theme = "default";
    BarConfig bar;
    FontConfig font;
    PowerConfig power;
    TrayConfig tray;
    TempConfig temp;
    WeatherConfig weather;
    MailConfig mail;
    std::vector<HeaderButton> header; // TOML key is `header_button`
    Actions actions;
    ThemeSwitcher themeSwitch;
    MonitoringDefaults graphDefaults;
    std::vector<PanelConfig> panel;

    bool operator==(const Config &) const = default;
};

/// Diagnostics from parsing or saving. Parsing is still lenient by default; a
/// non-empty list means the document is not strictly valid.
struct Diagnostics {
    std::vector<std::string> errors;

    bool ok() const { return errors.empty(); }
    void add(std::string message) { errors.push_back(std::move(message)); }
};

/// The canonical structural default. Note this differs from parsing
/// `DEFAULT_TOML` in one deliberate way: the starter file gives `top` a 3 s
/// interval, while this struct default uses 2 s (matching the Rust behavior).
Config defaultConfig();

/// Every panel in the default order, with the per-kind default intervals.
std::vector<PanelConfig> defaultPanels();

PanelConfig defaultPanelConfig();

/// The starter document written on first run. Parsing it gives the first-run
/// defaults (note `top` is 3 s here, not 2 s).
std::string_view defaultConfigToml();

// ---- parsing --------------------------------------------------------------

/// Parse a full config document. Missing keys use defaults. In strict mode,
/// wrong-typed present keys are reported in `diag`; in lenient mode they are
/// silently ignored (the equivalent of the Rust salvage path).
Config parseConfig(const toml::table &root, Diagnostics *diag = nullptr, bool strict = false);
Config parseConfigText(std::string_view text, Diagnostics *diag = nullptr, bool strict = false);

/// Parse one `[[panel]]` table. Returns nullopt when `type` is missing or not a
/// string (the Rust salvage path drops such panels).
std::optional<PanelConfig> parsePanel(const toml::table &table, std::string_view prefix,
                                      Diagnostics *diag = nullptr, bool strict = false);

std::optional<TempSensor> parseTempSensor(const toml::table &table, std::string_view prefix,
                                          Diagnostics *diag = nullptr, bool strict = false);
std::optional<HeaderButton> parseHeaderButton(const toml::table &table, std::string_view prefix,
                                              Diagnostics *diag = nullptr, bool strict = false);

// ---- serialization --------------------------------------------------------

toml::table toToml(const Config &config);
toml::table toToml(const BarConfig &bar);
toml::table toToml(const PanelConfig &panel);
toml::table toToml(const TempSensor &sensor);
toml::table toToml(const HeaderButton &button);
std::string toTomlText(const Config &config);
std::string toTomlText(const toml::table &table);

// ---- paths and files ------------------------------------------------------

std::filesystem::path configDir();
std::filesystem::path configPath();
std::filesystem::path backupPath();
std::filesystem::path themesDir();

/// One-time copy of the legacy `~/.config/xerotop/` tree into the new
/// `~/.config/xerotop-qt/` directory. Does nothing when the new config already
/// exists or the old one does not. Returns true when an import happened.
bool importLegacyConfig();

/// Load the config, writing the starter file on first run. A strict parse
/// failure backs up the original and returns the lenient salvage.
Config loadConfig(Diagnostics *diag = nullptr);

struct SaveResult {
    bool ok = false;
    std::string error;
    std::filesystem::path path;
};

/// Validate the edited document strictly, back up the current file, then write
/// it atomically. Comments are not preserved yet (Phase 6 moves the prefs app
/// onto this path and adds a toml_edit-style merge).
SaveResult saveConfigText(std::string_view editedToml);

/// Persist only the floating-bar placement (`bar.floating`, `bar.x`, `bar.y`),
/// leaving comments and every other key (including unsaved prefs edits) alone.
SaveResult saveBarPlacement(bool floating, int x, int y);

// ---- enum <-> TOML strings ------------------------------------------------

std::string_view tomlName(Edge value);
std::string_view tomlName(KernelFormat value);
std::string_view tomlName(TextColor value);
std::string_view tomlName(FontSize value);
std::string_view tomlName(CornerMode value);
std::string_view tomlName(OverlayTextCorner value);
std::string_view tomlName(NetLedMode value);
std::string_view tomlName(Align value);
std::string_view tomlName(Layer value);
std::string_view tomlName(HeaderSlot value);
std::string_view tomlName(ScaleProfile value);

std::optional<Edge> edgeFromToml(std::string_view);
std::optional<KernelFormat> kernelFormatFromToml(std::string_view);
std::optional<TextColor> textColorFromToml(std::string_view);
std::optional<FontSize> fontSizeFromToml(std::string_view);
std::optional<CornerMode> cornerModeFromToml(std::string_view);
std::optional<OverlayTextCorner> overlayTextCornerFromToml(std::string_view);
std::optional<NetLedMode> netLedModeFromToml(std::string_view);
std::optional<Align> alignFromToml(std::string_view);
std::optional<Layer> layerFromToml(std::string_view);
std::optional<HeaderSlot> headerSlotFromToml(std::string_view);
std::optional<ScaleProfile> scaleProfileFromToml(std::string_view);

constexpr std::string_view DEFAULT_THEME_NAME = "default";

} // namespace xerotop
