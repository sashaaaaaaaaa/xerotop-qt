#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <vector>

#include "toml_util.h"

namespace xerotop {
namespace {

using toml_util::Reader;

std::string trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos)
        return {};
    const auto end = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(begin, end - begin + 1));
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/// Reject pathological theme files before parsing them.
constexpr std::uintmax_t maxThemeFileBytes = 256 * 1024;

std::filesystem::path dataHome() {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg);
    if (const char *home = std::getenv("HOME"); home && *home)
        return std::filesystem::path(home) / ".local" / "share";
    return {};
}

/// Theme search roots, most specific first. The config directory is first,
/// then the XDG data dirs, so a user pack always shadows a system pack.
std::vector<std::filesystem::path> themeRoots() {
    std::vector<std::filesystem::path> roots;
    roots.push_back(themesDir());

    std::vector<std::filesystem::path> dataDirs;
    if (const std::filesystem::path home = dataHome(); !home.empty())
        dataDirs.push_back(home);
    std::string dirs = "/usr/local/share:/usr/share";
    if (const char *xdg = std::getenv("XDG_DATA_DIRS"); xdg && *xdg)
        dirs = xdg;
    std::string item;
    std::istringstream stream(dirs);
    while (std::getline(stream, item, ':')) {
        if (item.empty())
            continue;
        dataDirs.emplace_back(item);
    }
    for (const std::filesystem::path &dir : dataDirs)
        roots.push_back(dir / "xerotop-qt" / "themes");
    return roots;
}

struct ThemeCandidate {
    std::filesystem::path file;
    std::filesystem::path assetDir;
};

/// Flat `<root>/<name>.toml`, then a packed `<root>/<name>/theme.toml`.
std::vector<ThemeCandidate> themeCandidates(std::string_view name) {
    std::vector<ThemeCandidate> candidates;
    for (const std::filesystem::path &root : themeRoots()) {
        std::error_code error;
        const std::filesystem::path flat = root / (std::string(name) + ".toml");
        if (std::filesystem::is_regular_file(flat, error))
            candidates.push_back({flat, {}});
        const std::filesystem::path pack = root / std::string(name) / "theme.toml";
        if (std::filesystem::is_regular_file(pack, error))
            candidates.push_back({pack, pack.parent_path()});
    }
    return candidates;
}

std::optional<std::string> readThemeFile(const std::filesystem::path &file) {
    std::error_code error;
    const std::uintmax_t size = std::filesystem::file_size(file, error);
    if (error || size > maxThemeFileBytes)
        return std::nullopt;
    std::ifstream input(file, std::ios::binary);
    if (!input)
        return std::nullopt;
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

} // namespace

/// A surface image path must stay inside the pack directory. The asset layer
/// repeats this check after resolving symlinks; do the cheap textual reject
/// here so a bad theme fails during parsing rather than painting.
bool isSafeThemeAssetPath(std::string_view image) {
    if (image.empty())
        return false;
    const std::filesystem::path path{std::string(image)};
    if (path.is_absolute())
        return false;
    for (const std::filesystem::path &part : path) {
        if (part == "..")
            return false;
    }
    return true;
}

/// True when `path` is a strict descendant of `base` (both already absolute).
bool isInside(const std::filesystem::path &base, const std::filesystem::path &path) {
    auto baseIt = base.begin();
    auto pathIt = path.begin();
    for (; baseIt != base.end(); ++baseIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *baseIt)
            return false;
    }
    return pathIt != path.end();
}

const std::array<ColorField, 11> COLOR_FIELDS = {{
    {"background", "Background", false},
    {"foreground", "Foreground", false},
    {"label", "Header / accent", false},
    {"muted", "Muted", false},
    {"green", "Graph green", true},
    {"cyan", "Graph cyan", true},
    {"amber", "Graph amber", true},
    {"red", "Graph red", true},
    {"violet", "Graph violet", true},
    {"led_on", "Keyboard LED", false},
    {"graph_background", "Graph background", false},
}};

Theme defaultTheme() { return Theme{}; }

Palette Theme::palette() const {
    return Palette{
        .green = rgbaFromHex(green, 0.9),
        .cyan = rgbaFromHex(cyan, 0.9),
        .amber = rgbaFromHex(amber, 0.9),
        .red = rgbaFromHex(red, 0.9),
        .violet = rgbaFromHex(violet, 0.9),
    };
}

const std::string &themeColor(const Theme &theme, std::string_view key) {
    static const std::string empty;
    if (key == "background") return theme.background;
    if (key == "foreground") return theme.foreground;
    if (key == "label") return theme.label;
    if (key == "muted") return theme.muted;
    if (key == "green") return theme.green;
    if (key == "cyan") return theme.cyan;
    if (key == "amber") return theme.amber;
    if (key == "red") return theme.red;
    if (key == "violet") return theme.violet;
    if (key == "led_on") return theme.ledOn;
    if (key == "graph_background") return theme.graphBackground;
    return empty;
}

void setThemeColor(Theme &theme, std::string_view key, std::string value) {
    if (key == "background") theme.background = std::move(value);
    else if (key == "foreground") theme.foreground = std::move(value);
    else if (key == "label") theme.label = std::move(value);
    else if (key == "muted") theme.muted = std::move(value);
    else if (key == "green") theme.green = std::move(value);
    else if (key == "cyan") theme.cyan = std::move(value);
    else if (key == "amber") theme.amber = std::move(value);
    else if (key == "red") theme.red = std::move(value);
    else if (key == "violet") theme.violet = std::move(value);
    else if (key == "led_on") theme.ledOn = std::move(value);
    else if (key == "graph_background") theme.graphBackground = std::move(value);
}

std::array<int, 3> parseHex(std::string_view text) {
    std::string value = trim(text);
    if (!value.empty() && value.front() == '#')
        value.erase(value.begin());
    if (value.size() == 6) {
        const int r = (hexDigit(value[0]) << 4) | hexDigit(value[1]);
        const int g = (hexDigit(value[2]) << 4) | hexDigit(value[3]);
        const int b = (hexDigit(value[4]) << 4) | hexDigit(value[5]);
        if (r >= 0 && g >= 0 && b >= 0)
            return {r, g, b};
    }
    return {128, 128, 128};
}

std::string normalizeHex(std::string_view text) {
    const auto [r, g, b] = parseHex(text);
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", r, g, b);
    return buffer;
}

std::string lightenHex(std::string_view text, double factor) {
    const auto [r, g, b] = parseHex(text);
    const auto mix = [factor](int c) {
        return static_cast<int>(std::lround(static_cast<double>(c) +
                                            (255.0 - static_cast<double>(c)) * factor));
    };
    const int rr = std::clamp(mix(r), 0, 255);
    const int gg = std::clamp(mix(g), 0, 255);
    const int bb = std::clamp(mix(b), 0, 255);
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", rr, gg, bb);
    return buffer;
}

std::string sanitizeFont(std::string_view name) {
    std::string out;
    out.reserve(name.size());
    for (char c : name) {
        if (c == '"' || c == '\\' || c == ';' || c == '{' || c == '}' || c == '\n' ||
            c == '\r')
            continue;
        out.push_back(c);
    }
    return out;
}

Rgba rgbaFromHex(std::string_view text, double alpha) {
    const auto [r, g, b] = parseHex(text);
    return Rgba{static_cast<double>(r) / 255.0, static_cast<double>(g) / 255.0,
                static_cast<double>(b) / 255.0, alpha};
}

std::optional<MeterStyle> meterStyleFromToml(std::string_view text) {
    if (text == "glossy") return MeterStyle::Glossy;
    if (text == "flat") return MeterStyle::Flat;
    if (text == "krell") return MeterStyle::Krell;
    if (text == "slider") return MeterStyle::Slider;
    return std::nullopt;
}

std::string_view meterStyleToToml(MeterStyle style) {
    switch (style) {
    case MeterStyle::Glossy: return "glossy";
    case MeterStyle::Flat: return "flat";
    case MeterStyle::Krell: return "krell";
    case MeterStyle::Slider: return "slider";
    }
    return "glossy";
}

std::optional<SurfaceMode> surfaceModeFromToml(std::string_view text) {
    if (text == "tile") return SurfaceMode::Tile;
    if (text == "stretch") return SurfaceMode::Stretch;
    if (text == "nine-slice") return SurfaceMode::NineSlice;
    return std::nullopt;
}

std::string_view surfaceModeToToml(SurfaceMode mode) {
    switch (mode) {
    case SurfaceMode::Tile: return "tile";
    case SurfaceMode::Stretch: return "stretch";
    case SurfaceMode::NineSlice: return "nine-slice";
    }
    return "nine-slice";
}

std::optional<FrameAxis> frameAxisFromToml(std::string_view text) {
    if (text == "horizontal") return FrameAxis::Horizontal;
    if (text == "vertical") return FrameAxis::Vertical;
    return std::nullopt;
}

std::string_view frameAxisToToml(FrameAxis axis) {
    switch (axis) {
    case FrameAxis::Horizontal: return "horizontal";
    case FrameAxis::Vertical: return "vertical";
    }
    return "horizontal";
}

std::vector<std::string> embeddedThemeNames() {
    std::vector<std::string> names;
    names.reserve(embeddedThemes().size());
    for (const EmbeddedTheme &theme : embeddedThemes())
        names.emplace_back(theme.name);
    return names;
}

bool isValidThemeName(std::string_view name) {
    if (name.empty())
        return false;
    return std::all_of(name.begin(), name.end(), [](char c) {
        const bool alpha = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
        const bool digit = c >= '0' && c <= '9';
        return alpha || digit || c == '_' || c == '-';
    });
}

std::vector<std::string> listThemeNames() {
    std::vector<std::string> names{"default"};
    std::vector<std::string> found;
    for (const std::filesystem::path &root : themeRoots()) {
        std::error_code error;
        if (!std::filesystem::is_directory(root, error))
            continue;
        for (const auto &entry : std::filesystem::directory_iterator(root, error)) {
            if (entry.is_regular_file(error)) {
                if (entry.path().extension() != ".toml")
                    continue;
                const std::string stem = entry.path().stem().string();
                if (stem != "default" && isValidThemeName(stem))
                    found.push_back(stem);
            } else if (entry.is_directory(error)) {
                const std::string name = entry.path().filename().string();
                if (name == "default" || !isValidThemeName(name))
                    continue;
                if (std::filesystem::is_regular_file(entry.path() / "theme.toml", error))
                    found.push_back(name);
            }
        }
    }
    std::sort(found.begin(), found.end());
    found.erase(std::unique(found.begin(), found.end()), found.end());
    names.insert(names.end(), found.begin(), found.end());

    for (std::string &name : embeddedThemeNames()) {
        if (std::find(names.begin(), names.end(), name) == names.end())
            names.push_back(std::move(name));
    }
    return names;
}

namespace {

std::vector<std::filesystem::path> userThemePaths(std::string_view name) {
    std::vector<std::filesystem::path> paths;
    if (name == "default" || !isValidThemeName(name))
        return paths;
    std::error_code error;
    const std::filesystem::path dir = themesDir();
    const std::filesystem::path flat = dir / (std::string(name) + ".toml");
    if (std::filesystem::is_regular_file(flat, error))
        paths.push_back(flat);
    const std::filesystem::path pack = dir / std::string(name);
    if (std::filesystem::is_regular_file(pack / "theme.toml", error))
        paths.push_back(pack);
    return paths;
}

} // namespace

std::filesystem::path userThemePath(std::string_view name) {
    const std::vector<std::filesystem::path> paths = userThemePaths(name);
    return paths.empty() ? std::filesystem::path() : paths.front();
}

bool deleteUserTheme(std::string_view name, std::string *error) {
    const std::vector<std::filesystem::path> paths = userThemePaths(name);
    if (paths.empty()) {
        if (error)
            *error = "only themes in the user themes directory can be deleted";
        return false;
    }

    // Resolve symlinks before removing so a link cannot make the call delete a
    // directory outside the user's themes directory. The original paths are what
    // get removed, so a symlink itself is unlinked rather than its target.
    std::error_code ec;
    const std::filesystem::path root =
        std::filesystem::weakly_canonical(themesDir(), ec);
    if (ec) {
        if (error)
            *error = "cannot read the themes directory";
        return false;
    }
    for (const std::filesystem::path &path : paths) {
        const std::filesystem::path resolved =
            std::filesystem::weakly_canonical(path, ec);
        if (ec || !isInside(root, resolved)) {
            if (error)
                *error = "the theme resolves outside the themes directory";
            return false;
        }
    }

    // Remove both forms so a shadowed leftover cannot resurface after the
    // active copy is gone.
    for (const std::filesystem::path &path : paths) {
        if (std::filesystem::is_directory(path, ec))
            std::filesystem::remove_all(path, ec);
        else
            std::filesystem::remove(path, ec);
        if (ec) {
            if (error)
                *error = "cannot delete theme: " + ec.message();
            return false;
        }
    }
    return true;
}

Theme resolveTheme(std::string_view name) {
    std::string requested = name.empty() ? std::string("default") : std::string(name);
    if (!isValidThemeName(requested)) {
        std::fprintf(stderr, "xerotop-qt: invalid theme name '%s'; using default\n",
                     requested.c_str());
        return defaultTheme();
    }

    // 1. Config-dir themes, then XDG data dirs: flat file and pack per root.
    for (const ThemeCandidate &candidate : themeCandidates(requested)) {
        const std::optional<std::string> text = readThemeFile(candidate.file);
        if (!text) {
            std::fprintf(stderr, "xerotop-qt: theme '%s' at %s is unreadable or too large\n",
                         requested.c_str(), candidate.file.c_str());
            continue;
        }
        Diagnostics diagnostics;
        Theme theme = parseThemeText(*text, &diagnostics, true);
        if (!diagnostics.ok()) {
            std::fprintf(stderr, "xerotop-qt: theme '%s' at %s parse error\n", requested.c_str(),
                         candidate.file.c_str());
            continue;
        }
        theme.assetDir = candidate.assetDir.string();
        return theme;
    }

    // 2. Embedded preset.
    for (const EmbeddedTheme &embedded : embeddedThemes()) {
        if (embedded.name != requested)
            continue;
        Diagnostics diagnostics;
        Theme theme = parseThemeText(embedded.text, &diagnostics, true);
        if (diagnostics.ok())
            return theme;
        std::fprintf(stderr, "xerotop-qt: embedded theme '%s' parse error; using default\n",
                     requested.c_str());
        return defaultTheme();
    }

    // 3. Built-in default.
    if (requested != "default")
        std::fprintf(stderr, "xerotop-qt: theme '%s' not found; using built-in default\n",
                     requested.c_str());
    return defaultTheme();
}

Theme parseTheme(const toml::table &root, Diagnostics *diagnostics, bool strict) {
    Theme theme;
    Reader r(root, diagnostics, "", strict);
    theme.author = r.string("author", theme.author);
    theme.variantOf = r.string("variant_of", theme.variantOf);
    theme.variantLabel = r.string("variant_label", theme.variantLabel);
    theme.fontFamily = r.string("font_family", theme.fontFamily);
    theme.background = r.string("background", theme.background);
    theme.foreground = r.string("foreground", theme.foreground);
    theme.label = r.string("label", theme.label);
    theme.muted = r.string("muted", theme.muted);
    theme.clock = r.string("clock", theme.clock);
    theme.clockBold = r.boolean("clock_bold", theme.clockBold);
    theme.headingPosition = std::clamp(r.intValue("heading_position", theme.headingPosition), 0, 100);
    theme.headingYoff = std::clamp(r.intValue("heading_yoff", theme.headingYoff), 0, 64);
    theme.chartText = r.string("chart_text", theme.chartText);
    theme.chartTextAlt = r.string("chart_text_alt", theme.chartTextAlt);
    theme.chartTextOverlay = r.optionalBool("chart_text_overlay");
    theme.chartTextCorner =
        r.optionalEnumeration<OverlayTextCorner>("chart_text_corner", overlayTextCornerFromToml);
    theme.panelBorderColor = r.string("panel_border_color", theme.panelBorderColor);
    theme.panelBorderOpacity =
        r.number("panel_border_opacity", theme.panelBorderOpacity);
    theme.textMeterBg = r.string("text_meter_bg", theme.textMeterBg);
    theme.textMeterBgOpacity = r.number("text_meter_bg_opacity", theme.textMeterBgOpacity);
    theme.fontSmall = r.intValue("font_small", theme.fontSmall);
    theme.fontNormal = r.intValue("font_normal", theme.fontNormal);
    theme.fontLarge = r.intValue("font_large", theme.fontLarge);
    theme.labelBold = r.boolean("label_bold", theme.labelBold);
    theme.valueBold = r.boolean("value_bold", theme.valueBold);
    if (const toml::table *shadows = r.section("text_shadows")) {
        for (const char *role : {"label", "value", "clock"}) {
            if (const toml::table *entry = shadows->get_as<toml::table>(role)) {
                Reader shadow(*entry, diagnostics, std::string("text_shadows.") + role, strict);
                ThemeTextShadow value;
                value.color = shadow.string("color", value.color);
                value.x = shadow.intValue("x", value.x);
                value.y = shadow.intValue("y", value.y);
                theme.textShadows.insert_or_assign(role, std::move(value));
            }
        }
    }
    theme.green = r.string("green", theme.green);
    theme.cyan = r.string("cyan", theme.cyan);
    theme.amber = r.string("amber", theme.amber);
    theme.red = r.string("red", theme.red);
    theme.violet = r.string("violet", theme.violet);
    theme.ledOn = r.string("led_on", theme.ledOn);
    theme.graphBackground = r.string("graph_background", theme.graphBackground);
    theme.graphBackgroundOpacity =
        r.number("graph_background_opacity", theme.graphBackgroundOpacity);

    if (const toml::table *metrics = r.section("metrics")) {
        Reader m(*metrics, diagnostics, "metrics", strict);
        theme.metrics.panelPadding =
            m.intValue("panel_padding", theme.metrics.panelPadding);
        theme.metrics.panelSpacing =
            m.intValue("panel_spacing", theme.metrics.panelSpacing);
        theme.metrics.rowSpacing = m.intValue("row_spacing", theme.metrics.rowSpacing);
        theme.metrics.meterHeight = m.intValue("meter_height", theme.metrics.meterHeight);
        theme.metrics.chartHeight = m.intValue("chart_height", theme.metrics.chartHeight);
        theme.metrics.chartGridLines =
            m.intValue("chart_grid_lines", theme.metrics.chartGridLines);
        theme.metrics.chartGridWidth =
            m.intValue("chart_grid_width", theme.metrics.chartGridWidth);
        theme.metrics.iconWidth = m.intValue("icon_width", theme.metrics.iconWidth);
        theme.metrics.panelBorder = m.intValue("panel_border", theme.metrics.panelBorder);
        theme.metrics.rxLedX = m.intValue("rx_led_x", theme.metrics.rxLedX);
        theme.metrics.rxLedY = m.intValue("rx_led_y", theme.metrics.rxLedY);
        theme.metrics.txLedX = m.intValue("tx_led_x", theme.metrics.txLedX);
        theme.metrics.txLedY = m.intValue("tx_led_y", theme.metrics.txLedY);
    }

    if (const toml::table *graph = r.section("graph")) {
        Reader g(*graph, diagnostics, "graph", strict);
        theme.graph.gridColor = g.string("grid_color", theme.graph.gridColor);
        theme.graph.gridOpacity = g.number("grid_opacity", theme.graph.gridOpacity);
        theme.graph.inGridColor = g.string("in_grid_color", theme.graph.inGridColor);
        theme.graph.outGridColor = g.string("out_grid_color", theme.graph.outGridColor);
        theme.graph.gridTopBottom = g.boolean("grid_top_bottom", theme.graph.gridTopBottom);
        theme.graph.lineWidth = g.intValue("line_width", theme.graph.lineWidth);
        theme.graph.fillOpacity = g.number("fill_opacity", theme.graph.fillOpacity);
        theme.graph.scaleProfile =
            g.optionalEnumeration<ScaleProfile>("scale_profile", scaleProfileFromToml);
    }

    if (const toml::table *meter = r.section("meter")) {
        Reader m(*meter, diagnostics, "meter", strict);
        theme.meter.style =
            m.enumeration("style", theme.meter.style, meterStyleFromToml);
        theme.meter.track = m.string("track", theme.meter.track);
        theme.meter.trackOpacity =
            m.number("track_opacity", theme.meter.trackOpacity);
        theme.meter.indicator = m.string("indicator", theme.meter.indicator);
    }

    if (const toml::table *surfaces = r.section("surfaces")) {
        const Reader surfaceRoot(*surfaces, diagnostics, "surfaces", strict);
        const auto parseSurface = [&](std::string_view key) -> std::optional<ThemeSurface> {
            const std::string prefix = "surfaces." + std::string(key);
            const toml::table *table = surfaceRoot.section(key);
            if (!table)
                return std::nullopt;
            Reader sr(*table, diagnostics, prefix, strict);
            ThemeSurface surface;
            surface.image = sr.string("image");
            if (surface.image.empty())
                return std::nullopt;
            if (!isSafeThemeAssetPath(surface.image)) {
                if (strict && diagnostics)
                    diagnostics->add(prefix + ".image: must be a relative path inside the theme "
                                                   "pack");
                return std::nullopt;
            }
            surface.mode = sr.enumeration("mode", surface.mode, surfaceModeFromToml);
            surface.slice = std::max(0, sr.intValue("slice", surface.slice));
            surface.sliceLeft = std::clamp(sr.intValue("slice_left", surface.sliceLeft), -1, 256);
            surface.sliceRight =
                std::clamp(sr.intValue("slice_right", surface.sliceRight), -1, 256);
            surface.sliceTop = std::clamp(sr.intValue("slice_top", surface.sliceTop), -1, 256);
            surface.sliceBottom =
                std::clamp(sr.intValue("slice_bottom", surface.sliceBottom), -1, 256);
            surface.thickness = std::max(0, sr.intValue("thickness", surface.thickness));
            surface.frameAxis =
                sr.enumeration("frame_axis", surface.frameAxis, frameAxisFromToml);
            surface.opacity =
                std::clamp(sr.number("opacity", surface.opacity), 0.0, 1.0);
            surface.tint = sr.string("tint", surface.tint);
            surface.tintOpacity =
                std::clamp(sr.number("tint_opacity", surface.tintOpacity), 0.0, 1.0);
            surface.frames = std::max(1, sr.intValue("frames", surface.frames));
            return surface;
        };
        theme.surfaces.bar = parseSurface("bar");
        theme.surfaces.panel = parseSurface("panel");
        theme.surfaces.chart = parseSurface("chart");
        theme.surfaces.grid = parseSurface("grid");
        theme.surfaces.chartIn = parseSurface("chart_in");
        theme.surfaces.chartOut = parseSurface("chart_out");
        theme.surfaces.meterTrack = parseSurface("meter_track");
        theme.surfaces.meterIndicator = parseSurface("meter_indicator");
        theme.surfaces.netLeds = parseSurface("net_leds");
        theme.surfaces.frameTop = parseSurface("frame_top");
        theme.surfaces.frameBottom = parseSurface("frame_bottom");
        theme.surfaces.frameLeft = parseSurface("frame_left");
        theme.surfaces.frameRight = parseSurface("frame_right");
        if (auto surface = parseSurface("top")) {
            Reader topReader(*surfaceRoot.section("top"), diagnostics, "surfaces.top", strict);
            ThemeTopBanner banner;
            banner.surface = std::move(*surface);
            banner.height = std::max(0, topReader.intValue("height", 0));
            banner.keepAspect = topReader.boolean("keep_aspect", false);
            theme.surfaces.top = std::move(banner);
        }
        for (const auto &[key, node] : *surfaces) {
            (void)node;
            const std::string name(key.str());
            if (name.rfind("panel_icon_", 0) == 0) {
                const std::string kind = name.substr(11);
                if (auto surface = parseSurface(name))
                    theme.surfaces.panelIcons.insert_or_assign(kind, std::move(*surface));
            } else if (name.rfind("meter_track_", 0) == 0) {
                const std::string kind = name.substr(12);
                if (auto surface = parseSurface(name))
                    theme.surfaces.meterTrackByKind.insert_or_assign(kind, std::move(*surface));
            } else if (name.rfind("meter_indicator_", 0) == 0) {
                const std::string kind = name.substr(16);
                if (auto surface = parseSurface(name))
                    theme.surfaces.meterIndicatorByKind.insert_or_assign(kind, std::move(*surface));
            } else if (name.rfind("panel_", 0) == 0 && name != "panel_bg") {
                const std::string kind = name.substr(6);
                if (auto surface = parseSurface(name))
                    theme.surfaces.panelByKind.insert_or_assign(kind, std::move(*surface));
            }
        }
    }

    if (const toml::array *items = r.array("sensors")) {
        std::vector<TempSensor> sensors;
        std::size_t index = 0;
        for (const toml::node &item : *items) {
            const toml::table *entry = item.as_table();
            if (!entry) {
                if (strict && diagnostics)
                    diagnostics->add("sensors[" + std::to_string(index) +
                                     "]: expected a table");
                ++index;
                continue;
            }
            const std::string prefix = "sensors[" + std::to_string(index) + "]";
            if (auto sensor = parseTempSensor(*entry, prefix, diagnostics, strict))
                sensors.push_back(std::move(*sensor));
            ++index;
        }
        theme.sensors = std::move(sensors);
    }

    if (const toml::array *items = r.array("header")) {
        std::vector<HeaderButton> buttons;
        std::size_t index = 0;
        for (const toml::node &item : *items) {
            const toml::table *entry = item.as_table();
            if (!entry) {
                if (strict && diagnostics)
                    diagnostics->add("header[" + std::to_string(index) +
                                     "]: expected a table");
                ++index;
                continue;
            }
            const std::string prefix = "header[" + std::to_string(index) + "]";
            if (auto button = parseHeaderButton(*entry, prefix, diagnostics, strict))
                buttons.push_back(std::move(*button));
            ++index;
        }
        theme.header = std::move(buttons);
    }
    return theme;
}

std::vector<const ThemeSurface *> ThemeSurfaces::all() const {
    std::vector<const ThemeSurface *> out;
    for (const std::optional<ThemeSurface> *surface :
         {&bar, &panel, &chart, &grid, &chartIn, &chartOut, &meterTrack, &meterIndicator,
          &netLeds, &frameTop, &frameBottom, &frameLeft, &frameRight}) {
        if (*surface)
            out.push_back(&**surface);
    }
    if (top)
        out.push_back(&top->surface);
    for (const auto &[kind, surface] : panelByKind) {
        (void)kind;
        out.push_back(&surface);
    }
    for (const auto &[kind, surface] : meterTrackByKind) {
        (void)kind;
        out.push_back(&surface);
    }
    for (const auto &[kind, surface] : meterIndicatorByKind) {
        (void)kind;
        out.push_back(&surface);
    }
    for (const auto &[kind, surface] : panelIcons) {
        (void)kind;
        out.push_back(&surface);
    }
    return out;
}

Theme parseThemeText(std::string_view text, Diagnostics *diagnostics, bool strict) {
    try {
        const toml::table root = toml::parse(text, "theme.toml");
        return parseTheme(root, diagnostics, strict);
    } catch (const toml::parse_error &error) {
        if (strict && diagnostics)
            diagnostics->add(std::string(error.description()));
        return defaultTheme();
    }
}

toml::table toToml(const Theme &theme) {
    toml::table table;
    if (!theme.author.empty())
        table.insert("author", theme.author);
    if (!theme.variantOf.empty())
        table.insert("variant_of", theme.variantOf);
    if (!theme.variantLabel.empty())
        table.insert("variant_label", theme.variantLabel);
    table.insert("font_family", theme.fontFamily);
    table.insert("background", theme.background);
    table.insert("foreground", theme.foreground);
    table.insert("label", theme.label);
    table.insert("muted", theme.muted);
    // Optional accent colours are emitted only when they are actually set, so
    // existing themes do not grow new keys.
    if (!theme.clock.empty())
        table.insert("clock", theme.clock);
    if (theme.clockBold != Theme{}.clockBold)
        table.insert("clock_bold", theme.clockBold);
    // GKrellM-derived layout/text keys are omitted at their defaults so old
    // themes keep their historical serialization.
    if (theme.headingPosition != Theme{}.headingPosition)
        table.insert("heading_position", theme.headingPosition);
    if (theme.headingYoff != Theme{}.headingYoff)
        table.insert("heading_yoff", theme.headingYoff);
    if (!theme.chartText.empty())
        table.insert("chart_text", theme.chartText);
    if (!theme.chartTextAlt.empty())
        table.insert("chart_text_alt", theme.chartTextAlt);
    if (theme.chartTextOverlay)
        table.insert("chart_text_overlay", *theme.chartTextOverlay);
    if (theme.chartTextCorner && *theme.chartTextCorner != OverlayTextCorner::Auto)
        table.insert("chart_text_corner", std::string(tomlName(*theme.chartTextCorner)));
    if (!theme.panelBorderColor.empty()) {
        table.insert("panel_border_color", theme.panelBorderColor);
        table.insert("panel_border_opacity", theme.panelBorderOpacity);
    }
    if (!theme.textMeterBg.empty()) {
        table.insert("text_meter_bg", theme.textMeterBg);
        table.insert("text_meter_bg_opacity", theme.textMeterBgOpacity);
    }
    table.insert("font_small", theme.fontSmall);
    table.insert("font_normal", theme.fontNormal);
    table.insert("font_large", theme.fontLarge);
    // Only the non-default weight is emitted, so existing themes do not grow
    // new keys.
    if (theme.labelBold != Theme{}.labelBold)
        table.insert("label_bold", theme.labelBold);
    if (theme.valueBold != Theme{}.valueBold)
        table.insert("value_bold", theme.valueBold);
    if (!theme.textShadows.empty()) {
        toml::table shadows;
        for (const auto &[role, shadow] : theme.textShadows) {
            toml::table entry;
            entry.insert("color", shadow.color);
            entry.insert("x", shadow.x);
            entry.insert("y", shadow.y);
            shadows.insert(role, std::move(entry));
        }
        table.insert("text_shadows", std::move(shadows));
    }
    table.insert("green", theme.green);
    table.insert("cyan", theme.cyan);
    table.insert("amber", theme.amber);
    table.insert("red", theme.red);
    table.insert("violet", theme.violet);
    table.insert("led_on", theme.ledOn);
    table.insert("graph_background", theme.graphBackground);
    table.insert("graph_background_opacity", theme.graphBackgroundOpacity);

    // Emit the new sections only when they differ from their defaults, so an
    // existing flat theme keeps the same readable serialization.
    if (!(theme.metrics == ThemeMetrics{})) {
        toml::table metrics;
        metrics.insert("panel_padding", theme.metrics.panelPadding);
        metrics.insert("panel_spacing", theme.metrics.panelSpacing);
        metrics.insert("row_spacing", theme.metrics.rowSpacing);
        metrics.insert("meter_height", theme.metrics.meterHeight);
        metrics.insert("chart_height", theme.metrics.chartHeight);
        metrics.insert("chart_grid_lines", theme.metrics.chartGridLines);
        metrics.insert("chart_grid_width", theme.metrics.chartGridWidth);
        metrics.insert("icon_width", theme.metrics.iconWidth);
        metrics.insert("panel_border", theme.metrics.panelBorder);
        if (theme.metrics.rxLedX != ThemeMetrics{}.rxLedX)
            metrics.insert("rx_led_x", theme.metrics.rxLedX);
        if (theme.metrics.rxLedY != ThemeMetrics{}.rxLedY)
            metrics.insert("rx_led_y", theme.metrics.rxLedY);
        if (theme.metrics.txLedX != ThemeMetrics{}.txLedX)
            metrics.insert("tx_led_x", theme.metrics.txLedX);
        if (theme.metrics.txLedY != ThemeMetrics{}.txLedY)
            metrics.insert("tx_led_y", theme.metrics.txLedY);
        table.insert("metrics", std::move(metrics));
    }
    if (!(theme.graph == ThemeGraph{})) {
        toml::table graph;
        graph.insert("grid_color", theme.graph.gridColor);
        graph.insert("grid_opacity", theme.graph.gridOpacity);
        if (!theme.graph.inGridColor.empty())
            graph.insert("in_grid_color", theme.graph.inGridColor);
        if (!theme.graph.outGridColor.empty())
            graph.insert("out_grid_color", theme.graph.outGridColor);
        if (theme.graph.gridTopBottom)
            graph.insert("grid_top_bottom", true);
        graph.insert("line_width", theme.graph.lineWidth);
        graph.insert("fill_opacity", theme.graph.fillOpacity);
        if (theme.graph.scaleProfile)
            graph.insert("scale_profile", std::string(tomlName(*theme.graph.scaleProfile)));
        table.insert("graph", std::move(graph));
    }
    if (!(theme.meter == ThemeMeter{})) {
        toml::table meter;
        meter.insert("style", std::string(meterStyleToToml(theme.meter.style)));
        meter.insert("track", theme.meter.track);
        meter.insert("track_opacity", theme.meter.trackOpacity);
        meter.insert("indicator", theme.meter.indicator);
        table.insert("meter", std::move(meter));
    }

    if (theme.surfaces.hasAny()) {
        const auto surfaceTable = [](const ThemeSurface &surface) {
            toml::table out;
            out.insert("image", surface.image);
            if (surface.mode != SurfaceMode::NineSlice)
                out.insert("mode", std::string(surfaceModeToToml(surface.mode)));
            if (surface.slice != 4)
                out.insert("slice", surface.slice);
            if (surface.sliceLeft >= 0)
                out.insert("slice_left", surface.sliceLeft);
            if (surface.sliceRight >= 0)
                out.insert("slice_right", surface.sliceRight);
            if (surface.sliceTop >= 0)
                out.insert("slice_top", surface.sliceTop);
            if (surface.sliceBottom >= 0)
                out.insert("slice_bottom", surface.sliceBottom);
            if (surface.thickness > 0)
                out.insert("thickness", surface.thickness);
            if (surface.frameAxis != FrameAxis::Horizontal)
                out.insert("frame_axis", std::string(frameAxisToToml(surface.frameAxis)));
            if (surface.opacity != 1.0)
                out.insert("opacity", surface.opacity);
            if (surface.tint != "#000000")
                out.insert("tint", surface.tint);
            if (surface.tintOpacity != 0.0)
                out.insert("tint_opacity", surface.tintOpacity);
            if (surface.frames != 1)
                out.insert("frames", surface.frames);
            return out;
        };
        toml::table surfaces;
        if (theme.surfaces.bar)
            surfaces.insert("bar", surfaceTable(*theme.surfaces.bar));
        if (theme.surfaces.panel)
            surfaces.insert("panel", surfaceTable(*theme.surfaces.panel));
        if (theme.surfaces.chart)
            surfaces.insert("chart", surfaceTable(*theme.surfaces.chart));
        if (theme.surfaces.grid)
            surfaces.insert("grid", surfaceTable(*theme.surfaces.grid));
        if (theme.surfaces.chartIn)
            surfaces.insert("chart_in", surfaceTable(*theme.surfaces.chartIn));
        if (theme.surfaces.chartOut)
            surfaces.insert("chart_out", surfaceTable(*theme.surfaces.chartOut));
        if (theme.surfaces.meterTrack)
            surfaces.insert("meter_track", surfaceTable(*theme.surfaces.meterTrack));
        if (theme.surfaces.meterIndicator)
            surfaces.insert("meter_indicator", surfaceTable(*theme.surfaces.meterIndicator));
        if (theme.surfaces.netLeds)
            surfaces.insert("net_leds", surfaceTable(*theme.surfaces.netLeds));
        if (theme.surfaces.frameTop)
            surfaces.insert("frame_top", surfaceTable(*theme.surfaces.frameTop));
        if (theme.surfaces.frameBottom)
            surfaces.insert("frame_bottom", surfaceTable(*theme.surfaces.frameBottom));
        if (theme.surfaces.frameLeft)
            surfaces.insert("frame_left", surfaceTable(*theme.surfaces.frameLeft));
        if (theme.surfaces.frameRight)
            surfaces.insert("frame_right", surfaceTable(*theme.surfaces.frameRight));
        if (theme.surfaces.top) {
            toml::table top = surfaceTable(theme.surfaces.top->surface);
            if (theme.surfaces.top->height != 0)
                top.insert("height", theme.surfaces.top->height);
            if (theme.surfaces.top->keepAspect)
                top.insert("keep_aspect", true);
            surfaces.insert("top", std::move(top));
        }
        for (const auto &[kind, surface] : theme.surfaces.panelByKind)
            surfaces.insert("panel_" + kind, surfaceTable(surface));
        for (const auto &[kind, surface] : theme.surfaces.meterTrackByKind)
            surfaces.insert("meter_track_" + kind, surfaceTable(surface));
        for (const auto &[kind, surface] : theme.surfaces.meterIndicatorByKind)
            surfaces.insert("meter_indicator_" + kind, surfaceTable(surface));
        for (const auto &[kind, surface] : theme.surfaces.panelIcons)
            surfaces.insert("panel_icon_" + kind, surfaceTable(surface));
        table.insert("surfaces", std::move(surfaces));
    }

    if (theme.sensors) {
        toml::array sensors;
        for (const TempSensor &sensor : *theme.sensors)
            sensors.push_back(::xerotop::toToml(sensor));
        table.insert("sensors", std::move(sensors));
    }
    if (theme.header) {
        toml::array header;
        for (const HeaderButton &button : *theme.header)
            header.push_back(::xerotop::toToml(button));
        table.insert("header", std::move(header));
    }
    return table;
}

std::string toTomlText(const Theme &theme) {
    std::ostringstream out;
    out << toToml(theme);
    return out.str();
}

} // namespace xerotop
