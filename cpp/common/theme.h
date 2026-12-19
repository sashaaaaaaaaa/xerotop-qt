// Visual theme: colors + font, separate from structural config. Themes can be
// loaded from `~/.config/xerotop-qt/themes/<name>.toml`; the built-in default
// reproduces the original dark look, and four presets are embedded in the
// binary.

#pragma once

#include <array>
#include <optional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include <toml.hpp>

#include "config.h"
#include "palette.h"

namespace xerotop {

/// How a level meter is filled. `glossy` is the historical gradient, `flat` is
/// a solid fill and `krell` is a compact, hard-edged neon bar.
enum class MeterStyle { Glossy, Flat, Krell, Slider };

/// Theme-owned spacing and sizing. Defaults reproduce the historical layout.
struct ThemeMetrics {
    /// Inner hex padding of a panel box.
    int panelPadding = 4;
    /// Gap between widgets stacked inside a panel.
    int panelSpacing = 2;
    /// Gap between the label/meter/reading parts of a row.
    int rowSpacing = 4;
    /// Level bar height; 0 means "use [bar] meter_thickness".
    int meterHeight = 0;
    /// Standard history chart height (mini charts keep their own height).
    int chartHeight = 24;
    /// Horizontal chart grid lines; 0 disables them.
    int chartGridLines = 0;
    int chartGridWidth = 1;
    /// Width of meter icons; 0 means "auto" (label size).
    int iconWidth = 24;
    /// Optional panel border width; 0 disables it (themed surfaces use this).
    int panelBorder = 0;
    /// GKrellM net LED positions in panel pixels. A negative x is measured
    /// from the right edge. Only used when `surfaces.net_leds` is present.
    int rxLedX = 3;
    int rxLedY = 6;
    int txLedX = -3;
    int txLedY = 6;

    bool operator==(const ThemeMetrics &) const = default;
};

/// History chart painting style.
struct ThemeGraph {
    std::string gridColor = "#667788";
    double gridOpacity = 0.18;
    /// GKrellM draws data crosses a grid line in these per-series colours.
    /// Empty keeps the historical single-colour trace. Only written when set.
    std::string inGridColor;
    std::string outGridColor;
    /// GKrellM's `bg_grid_mode = 0` also draws the top and bottom grid lines.
    /// Off by default so existing packs keep their chart borders.
    bool gridTopBottom = false;
    int lineWidth = 1;
    double fillOpacity = 0.35;
    /// Source-app scaling description. Inert until `[bar] follow_theme_charts`
    /// is enabled in config.toml; omitted at the default.
    std::optional<ScaleProfile> scaleProfile;

    bool operator==(const ThemeGraph &) const = default;
};

/// Level meter painting style.
struct ThemeMeter {
    MeterStyle style = MeterStyle::Glossy;
    std::string track = "#ffffff";
    double trackOpacity = 0.10;
    /// Empty means "use the series colour".
    std::string indicator = "";

    bool operator==(const ThemeMeter &) const = default;
};

/// How an image surface is stretched over its target rectangle.
enum class SurfaceMode { Tile, Stretch, NineSlice };

/// Axis a sprite sheet is sliced along: horizontally (xerotop's historical
/// layout) or vertically (GKrellM krells).
enum class FrameAxis { Horizontal, Vertical };

/// One image-backed surface in a theme pack. Paths are relative to the pack
/// directory (`Theme::assetDir`) and are never absolute.
struct ThemeSurface {
    std::string image;
    SurfaceMode mode = SurfaceMode::NineSlice;
    /// Nine-slice corner/edge size in image pixels.
    int slice = 4;
    double opacity = 1.0;
    std::string tint = "#000000";
    double tintOpacity = 0.0;
    /// Sprite-sheet frames (meter indicator); 1 = a single image.
    int frames = 1;
    /// Per-edge nine-slice overrides; -1 means "use `slice`".
    int sliceLeft = -1;
    int sliceRight = -1;
    int sliceTop = -1;
    int sliceBottom = -1;
    /// Frame strip extent perpendicular to its long axis; 0 uses the image
    /// size. Also namespaces naturally for future fixed-size surfaces.
    int thickness = 0;
    FrameAxis frameAxis = FrameAxis::Horizontal;

    bool operator==(const ThemeSurface &) const = default;
};

/// The leading full-width banner is distinct from the bar background.
struct ThemeTopBanner {
    ThemeSurface surface;
    int height = 0;
    bool keepAspect = false;
    bool operator==(const ThemeTopBanner &) const = default;
};

/// Image surfaces a theme pack may provide. Absent surfaces fall back to the
/// palette-painted look, so flat `.toml` themes remain valid.
struct ThemeSurfaces {
    std::optional<ThemeSurface> bar;
    std::optional<ThemeSurface> panel;
    std::optional<ThemeSurface> chart;
    /// GKrellM `bg_grid`: stretched horizontal strip stamped at each chart grid row.
    std::optional<ThemeSurface> grid;
    std::optional<ThemeSurface> chartIn;
    std::optional<ThemeSurface> chartOut;
    std::optional<ThemeSurface> meterTrack;
    std::optional<ThemeSurface> meterIndicator;
    /// GKrellM's `net/decal_net_leds`: four vertical frames in the order
    /// rx_off, rx_on, tx_off, tx_on.
    std::optional<ThemeSurface> netLeds;
    std::optional<ThemeSurface> frameTop;
    std::optional<ThemeSurface> frameBottom;
    std::optional<ThemeSurface> frameLeft;
    std::optional<ThemeSurface> frameRight;
    std::optional<ThemeTopBanner> top;
    /// Per-panel overrides; keys are xerotop panel kinds.
    std::map<std::string, ThemeSurface> panelByKind;
    /// Per-kind meter surfaces; keys are xerotop panel kinds.
    std::map<std::string, ThemeSurface> meterTrackByKind;
    std::map<std::string, ThemeSurface> meterIndicatorByKind;
    /// Per-kind icon artwork, keyed by xerotop panel kind.
    std::map<std::string, ThemeSurface> panelIcons;

    /// Every referenced surface, the banner's included. Save/validate paths use
    /// this so a new surface kind cannot be forgotten in one of them.
    std::vector<const ThemeSurface *> all() const;
    bool hasAny() const { return !all().empty(); }
    bool operator==(const ThemeSurfaces &) const = default;
};

/// Drop shadow painted behind role text. Alpha is carried by `color` (including
/// #AARRGGBB); offsets are device-independent pixels.
struct ThemeTextShadow {
    std::string color = "#000000";
    int x = 1;
    int y = 1;
    bool operator==(const ThemeTextShadow &) const = default;
};

struct Theme {
    /// Credit from an imported theme (GKrellM `gkrellmrc author`).
    /// Empty keeps existing themes unchanged.
    std::string author;
    /// Optional variant metadata (e.g. GKrellM theme alternatives). A variant
    /// belongs to a base theme name and carries a human label for the picker.
    /// Omitted when empty so existing themes keep their serialization.
    std::string variantOf;
    std::string variantLabel;
    std::string fontFamily = "FiraCode Nerd Font Mono";
    std::string background = "#101014";
    std::string foreground = "#ccddee";
    std::string label = "#99aabb";
    std::string muted = "#667788";
    /// Optional clock-time colour; empty keeps the label colour.
    std::string clock = "";
    /// The clock time is bold by default; krellix leaves it normal.
    bool clockBold = true;
    /// GKrellM-style heading placement: percent of the row width (0 keeps the
    /// historical left-aligned heading, 50 centres it) and a top offset in px.
    int headingPosition = 0;
    int headingYoff = 0;
    /// Colours for readings drawn over a history chart. Empty keeps the
    /// historical value/sub colours so existing themes render unchanged.
    std::string chartText;
    std::string chartTextAlt;
    /// GKrellM draws its readings on the chart. When set, imported themes turn
    /// that on for panels whose `overlay_text` is unset.
    std::optional<bool> chartTextOverlay;
    /// Default corner for overlaid readings. Unset (or `auto`) keeps each
    /// reading's historical role-dependent placement; panels can override it.
    std::optional<OverlayTextCorner> chartTextCorner;
    /// Optional panel border colour. Empty keeps the historical `muted` at 50%
    /// alpha; the opacity only applies when a colour is set.
    std::string panelBorderColor = "";
    double panelBorderOpacity = 1.0;
    /// Optional background behind text-only meter rows (uptime). Empty paints
    /// nothing.
    std::string textMeterBg = "";
    double textMeterBgOpacity = 1.0;
    int fontSmall = 10;
    int fontNormal = 12;
    int fontLarge = 18;
    /// Font weights per text role. Defaults reproduce the historical look
    /// (bold labels, normal values); krellix uses the opposite convention.
    bool labelBold = true;
    bool valueBold = false;
    /// Optional shadows keyed by `label`, `value`, or `clock` text role.
    std::map<std::string, ThemeTextShadow> textShadows;
    std::string green = "#66ff66";
    std::string cyan = "#66ccff";
    std::string amber = "#ffbf4d";
    std::string red = "#ff7366";
    std::string violet = "#c78cff";
    std::string ledOn = "#5fd75f";
    std::string graphBackground = "#000000";
    double graphBackgroundOpacity = 0.25;
    ThemeMetrics metrics;
    ThemeGraph graph;
    ThemeMeter meter;
    ThemeSurfaces surfaces;
    /// Directory relative surface paths resolve against. Set by resolveTheme()
    /// for packed themes; never serialized.
    std::string assetDir;
    std::optional<std::vector<TempSensor>> sensors;
    std::optional<std::vector<HeaderButton>> header;

    Palette palette() const;

    bool operator==(const Theme &) const = default;
};

Theme defaultTheme();

struct ColorField {
    std::string_view key;
    std::string_view label;
    bool graph;
};

extern const std::array<ColorField, 11> COLOR_FIELDS;

/// The editable colour for a TOML field name, or an empty string.
const std::string &themeColor(const Theme &theme, std::string_view key);
/// Write an editable colour by TOML field name. Unknown keys are ignored.
void setThemeColor(Theme &theme, std::string_view key, std::string value);

/// `#rrggbb` (or `rrggbb`) -> 0..255 components; malformed falls back to mid grey.
std::array<int, 3> parseHex(std::string_view text);
std::string normalizeHex(std::string_view text);
std::string lightenHex(std::string_view text, double factor);
std::string sanitizeFont(std::string_view name);
Rgba rgbaFromHex(std::string_view text, double alpha);

std::optional<MeterStyle> meterStyleFromToml(std::string_view text);
std::string_view meterStyleToToml(MeterStyle style);

std::optional<SurfaceMode> surfaceModeFromToml(std::string_view text);
std::string_view surfaceModeToToml(SurfaceMode mode);
std::optional<FrameAxis> frameAxisFromToml(std::string_view text);
std::string_view frameAxisToToml(FrameAxis axis);

/// True when a surface image path is relative and stays inside its pack.
bool isSafeThemeAssetPath(std::string_view image);

/// One built-in theme. Defined by a generated translation unit that embeds
/// `themes/*.toml`, mirroring the Rust `include_str!` list.
struct EmbeddedTheme {
    std::string_view name;
    std::string_view text;
};

const std::vector<EmbeddedTheme> &embeddedThemes();
std::vector<std::string> embeddedThemeNames();

/// Strict slug so a name cannot escape the themes directory.
bool isValidThemeName(std::string_view name);

/// Resolve a theme: filesystem -> embedded -> built-in default.
Theme resolveTheme(std::string_view name);

/// "default", then filesystem theme stems sorted, then embedded names.
std::vector<std::string> listThemeNames();

/// The user-writable copy of `name` in `themesDir()`: a flat
/// `<name>.toml` or a `<name>/theme.toml` pack. Empty for the built-in
/// default, embedded presets and system-installed themes.
std::filesystem::path userThemePath(std::string_view name);

/// Remove the user-writable copy of `name` (flat file or pack directory).
/// Built-in and system themes are refused. On failure `error` explains why.
bool deleteUserTheme(std::string_view name, std::string *error = nullptr);

Theme parseTheme(const toml::table &root, Diagnostics *diagnostics = nullptr,
                 bool strict = false);
Theme parseThemeText(std::string_view text, Diagnostics *diagnostics = nullptr,
                     bool strict = false);

toml::table toToml(const Theme &theme);
std::string toTomlText(const Theme &theme);

} // namespace xerotop
