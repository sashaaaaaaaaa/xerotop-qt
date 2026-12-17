#include "theme_import.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <vector>

#include <QByteArray>
#include <QColor>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QString>

#include "config.h"
#include "theme.h"

namespace xerotop {
namespace {

namespace fs = std::filesystem;

/// krellix caps theme.json at 256 KiB; keep the same limit.
constexpr std::uintmax_t maxThemeJsonBytes = 256 * 1024;

bool isInside(const fs::path &base, const fs::path &path) {
    auto baseIt = base.begin();
    auto pathIt = path.begin();
    for (; baseIt != base.end(); ++baseIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *baseIt)
            return false;
    }
    return true;
}

std::string readThemeJson(const fs::path &path, std::string *error) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) {
        *error = "theme.json not found in the selected directory";
        return {};
    }
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec) {
        *error = "cannot read theme.json";
        return {};
    }
    if (size > maxThemeJsonBytes) {
        *error = "theme.json is larger than 256 KiB";
        return {};
    }
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        *error = "cannot read theme.json";
        return {};
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    std::string text = buffer.str();
    if (text.empty())
        *error = "theme.json is empty";
    return text;
}

std::string jsonString(const QJsonObject &object, const char *key) {
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isString() ? value.toString().toStdString() : std::string();
}

int jsonInt(const QJsonObject &object, const char *key, int fallback) {
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isDouble() ? static_cast<int>(std::lround(value.toDouble())) : fallback;
}

double jsonDouble(const QJsonObject &object, const char *key, double fallback) {
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isDouble() ? value.toDouble() : fallback;
}

/// A krellix colour value: either a CSS string or a gradient object whose stops
/// are [position, "#rrggbb"]. xerotop-qt paints flat colours, so a gradient is
/// approximated by an area-weighted average of its stops: each stop counts for
/// half the ramp on either side of it, so a very short segment cannot outweigh
/// a long one the way "the stop nearest the middle" did.
QColor jsonColor(const QJsonValue &value) {
    if (value.isString())
        return QColor(value.toString());
    if (!value.isObject())
        return {};
    const QJsonArray stops = value.toObject().value(QStringLiteral("stops")).toArray();
    struct Stop {
        double position = 0.0;
        QColor color;
    };
    std::vector<Stop> sorted;
    for (const QJsonValue &stop : stops) {
        const QJsonArray pair = stop.toArray();
        if (pair.size() < 2)
            continue;
        const QColor color(pair.at(1).toString());
        if (!color.isValid())
            continue;
        double position = pair.at(0).toDouble(0.5);
        if (!std::isfinite(position))
            position = 0.5;
        sorted.push_back({std::clamp(position, 0.0, 1.0), color});
    }
    if (sorted.empty())
        return {};
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Stop &left, const Stop &right) {
                         return left.position < right.position;
                     });
    if (sorted.size() == 1)
        return sorted.front().color;

    double totalWeight = 0.0;
    double red = 0.0;
    double green = 0.0;
    double blue = 0.0;
    double alpha = 0.0;
    for (std::size_t i = 0; i < sorted.size(); ++i) {
        const double before =
            i > 0 ? sorted[i].position - sorted[i - 1].position : 0.0;
        const double after =
            i + 1 < sorted.size() ? sorted[i + 1].position - sorted[i].position : 0.0;
        const double weight = (before + after) / 2.0;
        totalWeight += weight;
        red += sorted[i].color.redF() * weight;
        green += sorted[i].color.greenF() * weight;
        blue += sorted[i].color.blueF() * weight;
        alpha += sorted[i].color.alphaF() * weight;
    }
    if (totalWeight <= 0.0) {
        // Every stop sits at the same position; average them equally.
        totalWeight = static_cast<double>(sorted.size());
        for (const Stop &stop : sorted) {
            red += stop.color.redF();
            green += stop.color.greenF();
            blue += stop.color.blueF();
            alpha += stop.color.alphaF();
        }
    }
    QColor color;
    color.setRgbF(static_cast<float>(std::clamp(red / totalWeight, 0.0, 1.0)),
                  static_cast<float>(std::clamp(green / totalWeight, 0.0, 1.0)),
                  static_cast<float>(std::clamp(blue / totalWeight, 0.0, 1.0)),
                  static_cast<float>(std::clamp(alpha / totalWeight, 0.0, 1.0)));
    return color;
}

/// A colour and its own alpha. krellix packs opacity into the colour, while
/// xerotop keeps a separate opacity field for most surfaces.
struct ColorRgba {
    QString hex;
    double alpha = 1.0;

    bool valid() const { return !hex.isEmpty(); }
};

ColorRgba rgbaColor(const QJsonObject &object, const char *key) {
    const QColor color = jsonColor(object.value(QLatin1String(key)));
    if (!color.isValid())
        return {};
    return {color.name(QColor::HexRgb), color.alphaF()};
}

/// A colour from `object[key]`, normalised to #rrggbb (alpha dropped). Invalid
/// or missing values keep the built-in default.
QString hexColor(const QJsonObject &object, const char *key) {
    const QColor color = jsonColor(object.value(QLatin1String(key)));
    return color.isValid() ? color.name(QColor::HexRgb) : QString();
}

bool jsonBool(const QJsonObject &object, const char *key, bool fallback) {
    const QJsonValue value = object.value(QLatin1String(key));
    return value.isBool() ? value.toBool() : fallback;
}

/// krellix's Krell::sizeHint() slims the requested height to two thirds.
int slimMeterHeight(int height) {
    return std::clamp(static_cast<int>(std::lround(height * 2.0 / 3.0)), 2, 64);
}

/// krellix screens are laid out in points; xerotop-qt font sizes are pixels.
int pointsToPixels(int points) {
    const int clamped = std::clamp(points, 1, 72);
    return std::clamp(static_cast<int>(std::lround(clamped * 4.0 / 3.0)), 1, 96);
}

std::string fontFamily(const QJsonObject &fonts) {
    const QString direct = QString::fromStdString(jsonString(fonts, "family"));
    if (!direct.isEmpty())
        return direct.toStdString();
    for (const char *key : {"label", "value", "panel_title"}) {
        const QJsonObject object = fonts.value(QLatin1String(key)).toObject();
        const QString family = QString::fromStdString(jsonString(object, "family"));
        if (!family.isEmpty())
            return family.toStdString();
    }
    return {};
}

/// A krellix `images.*` entry: a bare filename or an object with image, frames,
/// mode and slice.
struct ImageRef {
    std::string image;
    int frames = 1;
    SurfaceMode mode = SurfaceMode::Tile;
    int slice = 0;
};

std::optional<ImageRef> imageRef(const QJsonValue &value) {
    ImageRef ref;
    if (value.isString()) {
        ref.image = value.toString().toStdString();
    } else if (value.isObject()) {
        const QJsonObject object = value.toObject();
        ref.image = jsonString(object, "image");
        ref.frames = std::max(1, jsonInt(object, "frames", 1));
        ref.slice = std::clamp(jsonInt(object, "slice", 0), 0, 256);
        const std::string mode = jsonString(object, "mode");
        if (mode == "stretch")
            ref.mode = SurfaceMode::Stretch;
        else if (mode == "nine-slice" || ref.slice > 0)
            ref.mode = SurfaceMode::NineSlice;
    }
    if (ref.image.empty())
        return std::nullopt;
    return ref;
}

ThemeSurface surfaceFrom(const ImageRef &ref) {
    ThemeSurface surface;
    surface.image = ref.image;
    surface.mode = ref.mode;
    surface.slice = ref.slice;
    return surface;
}

/// Convert a krellix `surfaces.*` entry. `overlays` are ignored by the caller.
std::optional<ThemeSurface> objectSurface(const QJsonObject &object, SurfaceMode mode) {
    ThemeSurface surface;
    surface.image = jsonString(object, "image");
    if (surface.image.empty())
        return std::nullopt;
    surface.mode = mode;
    const int slice = std::clamp(jsonInt(object, "slice", 0), 0, 256);
    if (slice > 0) {
        surface.mode = SurfaceMode::NineSlice;
        surface.slice = slice;
    }
    surface.opacity = std::clamp(jsonDouble(object, "opacity", 1.0), 0.0, 1.0);
    const QColor tint(QString::fromStdString(jsonString(object, "tint")));
    if (tint.isValid()) {
        // krellix uses #AARRGGBB; split alpha into the surface tint opacity.
        surface.tint = tint.name(QColor::HexRgb).toStdString();
        surface.tintOpacity = tint.alphaF();
    }
    return surface;
}

std::string joinNotes(const std::set<std::string> &notes) {
    std::string out;
    for (const std::string &note : notes) {
        if (!out.empty())
            out += ", ";
        out += note;
    }
    return out;
}

} // namespace

std::string krellixThemeRoot() {
    std::vector<fs::path> roots;
    if (const char *config = std::getenv("XDG_CONFIG_HOME"); config && *config) {
        roots.emplace_back(fs::path(config) / "krellix" / "themes");
    } else if (const char *home = std::getenv("HOME"); home && *home) {
        roots.emplace_back(fs::path(home) / ".config" / "krellix" / "themes");
    }
    if (const char *data = std::getenv("XDG_DATA_HOME"); data && *data)
        roots.emplace_back(fs::path(data) / "krellix" / "themes");
    roots.emplace_back("/usr/share/krellix/themes");

    for (const fs::path &root : roots) {
        std::error_code ec;
        if (fs::is_directory(root, ec))
            return root.string();
    }
    return roots.empty() ? std::string() : roots.front().string();
}

std::string sanitizeThemeName(const std::string &raw) {
    std::string out;
    for (char character : raw) {
        const unsigned char c = static_cast<unsigned char>(character);
        if (std::isalnum(c) || c == '_' || c == '-')
            out.push_back(static_cast<char>(std::tolower(c)));
        else if (out.empty() || out.back() != '-')
            out.push_back('-');
    }
    while (!out.empty() && out.back() == '-')
        out.pop_back();
    // "default" is the built-in theme; importing over it would be confusing.
    if (out.empty() || out == "default")
        return {};
    if (out.size() > 64) {
        out.resize(64);
        while (!out.empty() && out.back() == '-')
            out.pop_back();
    }
    return out;
}

std::string importedThemeName(const std::string &sourceDirectory) {
    if (!sourceDirectory.empty()) {
        std::error_code ec;
        const fs::path source = fs::weakly_canonical(fs::path(sourceDirectory), ec);
        if (!ec && fs::is_directory(source, ec)) {
            std::string readError;
            const std::string text = readThemeJson(source / "theme.json", &readError);
            if (!text.empty()) {
                QJsonParseError parseError;
                const QJsonDocument document =
                    QJsonDocument::fromJson(QByteArray::fromStdString(text), &parseError);
                if (parseError.error == QJsonParseError::NoError && document.isObject()) {
                    const std::string fromJson =
                        sanitizeThemeName(jsonString(document.object(), "name"));
                    if (!fromJson.empty())
                        return fromJson;
                }
            }
        }
    }

    const std::string fromDirectory =
        sanitizeThemeName(fs::path(sourceDirectory).filename().string());
    return fromDirectory.empty() ? std::string("krellix-theme") : fromDirectory;
}

ThemeImportResult importKrellixTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName) {
    ThemeImportResult result;
    result.name = preferredName.empty() ? importedThemeName(sourceDirectory) : preferredName;

    std::error_code ec;
    const fs::path source = fs::weakly_canonical(fs::path(sourceDirectory), ec);
    if (sourceDirectory.empty() || ec || !fs::is_directory(source, ec)) {
        result.error = "not a directory: " + sourceDirectory;
        return result;
    }

    std::string readError;
    const std::string text = readThemeJson(source / "theme.json", &readError);
    if (text.empty()) {
        result.error = readError;
        return result;
    }

    QJsonParseError parseError;
    const QJsonDocument document =
        QJsonDocument::fromJson(QByteArray::fromStdString(text), &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        result.error = "theme.json is not valid JSON";
        return result;
    }
    const QJsonObject root = document.object();

    if (result.name == "default" || result.name.size() > 64 ||
        !isValidThemeName(result.name)) {
        result.error = "invalid theme name '" + result.name + "'";
        return result;
    }
    const fs::path pack = themesDir() / result.name;
    const fs::path flat = themesDir() / (result.name + ".toml");
    if (fs::exists(pack, ec) || fs::exists(flat, ec)) {
        result.nameTaken = true;
        result.error = "a theme named '" + result.name + "' already exists";
        return result;
    }

    Theme theme = defaultTheme();
    theme.surfaces = ThemeSurfaces{};
    // Descriptive data only: inert unless `[bar] follow_theme_charts` is on.
    theme.graph.scaleProfile = ScaleProfile::Krellix;
    // Krellix level meters are moving-notch sliders rather than filled bars.
    theme.meter.style = MeterStyle::Slider;
    // A sparse krellix theme still renders with krellix's defaults: start from
    // those instead of letting missing keys inherit xerotop's smaller charts,
    // disabled grid and borderless panels.
    theme.metrics.panelPadding = 4;
    theme.metrics.panelSpacing = 2;
    theme.metrics.panelBorder = 1;
    theme.metrics.chartHeight = 32;
    theme.metrics.chartGridLines = 5;
    theme.metrics.chartGridWidth = 1;
    theme.metrics.iconWidth = 16;
    theme.metrics.meterHeight = slimMeterHeight(8);
    // Krellix fills single-series chart areas with alpha 110/255.
    theme.graph.fillOpacity = 110.0 / 255.0;
    std::set<std::string> ignored;
    std::set<std::string> caveats;

    // ---- colours ---------------------------------------------------------
    // v2 krellix themes carry the text colours in text_styles; colors wins when
    // both are present.
    const QJsonObject textStyles = root.value(QStringLiteral("text_styles")).toObject();
    const auto applyTextStyle = [&textStyles](const char *key, std::string *target) {
        const QJsonObject style = textStyles.value(QLatin1String(key)).toObject();
        const QString color = hexColor(style, "color");
        if (!color.isEmpty())
            *target = color.toStdString();
    };
    applyTextStyle("text_primary", &theme.foreground);
    applyTextStyle("text_secondary", &theme.label);

    const QJsonObject colors = root.value(QStringLiteral("colors")).toObject();
    const auto applyColor = [&colors](const char *key, std::string *target) {
        const QString color = hexColor(colors, key);
        if (!color.isEmpty())
            *target = color.toStdString();
    };
    applyColor("panel_bg", &theme.background);
    applyColor("text_primary", &theme.foreground);
    applyColor("text_secondary", &theme.label);
    applyColor("krell_indicator", &theme.meter.indicator);
    applyColor("chart_line_cpu", &theme.green);
    applyColor("chart_line_mem", &theme.violet);
    applyColor("chart_line_net_rx", &theme.cyan);
    applyColor("chart_line_net_tx", &theme.amber);
    applyColor("chart_line_disk", &theme.red);
    // colors wins over text_styles when both carry the clock colour.
    QString clockColor = hexColor(colors, "text_clock");
    if (clockColor.isEmpty()) {
        clockColor =
            hexColor(textStyles.value(QStringLiteral("text_clock")).toObject(), "color");
    }
    if (!clockColor.isEmpty())
        theme.clock = clockColor.toStdString();

    // Grid, track and chart background carry their own alpha in krellix. Keep
    // it instead of snapping them to xerotop's faint defaults; an opaque
    // #rrggbb becomes opacity 1.0, and an absent key keeps the default.
    if (const ColorRgba color = rgbaColor(colors, "chart_bg"); color.valid()) {
        theme.graphBackground = color.hex.toStdString();
        theme.graphBackgroundOpacity = color.alpha;
    }
    if (const ColorRgba color = rgbaColor(colors, "krell_track"); color.valid()) {
        theme.meter.track = color.hex.toStdString();
        theme.meter.trackOpacity = color.alpha;
    }
    if (const ColorRgba color = rgbaColor(colors, "chart_grid"); color.valid()) {
        theme.graph.gridColor = color.hex.toStdString();
        theme.graph.gridOpacity = color.alpha;
    }
    if (const ColorRgba color = rgbaColor(colors, "panel_border"); color.valid()) {
        theme.panelBorderColor = color.hex.toStdString();
        theme.panelBorderOpacity = color.alpha;
    }
    if (const ColorRgba color = rgbaColor(colors, "text_meter_bg"); color.valid()) {
        theme.textMeterBg = color.hex.toStdString();
        theme.textMeterBgOpacity = color.alpha;
    }
    if (colors.contains(QStringLiteral("net_krell_track")) ||
        colors.contains(QStringLiteral("net_krell_indicator")))
        ignored.insert("network krell colours");
    for (const QString &key : colors.keys()) {
        if (colors.value(key).toObject().contains(QStringLiteral("stops"))) {
            ignored.insert("gradient colours approximated");
            break;
        }
    }

    // ---- fonts -----------------------------------------------------------
    const QJsonObject fonts = root.value(QStringLiteral("fonts")).toObject();
    if (const std::string family = fontFamily(fonts); !family.empty())
        theme.fontFamily = family;
    const QJsonObject labelFont = fonts.value(QStringLiteral("label")).toObject();
    const int labelPoints = jsonInt(labelFont, "size", 0);
    if (labelPoints > 0)
        theme.fontSmall = pointsToPixels(labelPoints);
    const QJsonObject valueFont = fonts.value(QStringLiteral("value")).toObject();
    const int valuePoints = jsonInt(valueFont, "size", 0);
    if (valuePoints > 0)
        theme.fontNormal = pointsToPixels(valuePoints);
    // Krellix bolds values and leaves labels normal, the opposite of xerotop's
    // historical default. Missing blocks keep the krellix convention.
    theme.labelBold = jsonBool(labelFont, "bold", false);
    theme.valueBold = jsonBool(valueFont, "bold", true);
    // xerotop-qt's large size drives the clock; krellix keeps it in `time`.
    const QJsonObject timeFont = fonts.value(QStringLiteral("time")).toObject();
    const int timePoints = jsonInt(timeFont, "size", 0);
    const int titlePoints =
        jsonInt(fonts.value(QStringLiteral("panel_title")).toObject(), "size", 0);
    if (timePoints > 0)
        theme.fontLarge = pointsToPixels(timePoints);
    else if (titlePoints > 0)
        theme.fontLarge = pointsToPixels(titlePoints);
    else if (labelPoints > 0)
        theme.fontLarge = pointsToPixels(labelPoints + 2); // headings inherit label + 2pt
    // Krellix sets the time weight explicitly; keep xerotop's bold clock when
    // the theme omits it.
    theme.clockBold = jsonBool(timeFont, "bold", theme.clockBold);

    // ---- metrics ---------------------------------------------------------
    const QJsonObject metrics = root.value(QStringLiteral("metrics")).toObject();
    theme.metrics.panelPadding = std::clamp(
        jsonInt(metrics, "panel_padding", theme.metrics.panelPadding), 0, 256);
    theme.metrics.panelSpacing = std::clamp(
        jsonInt(metrics, "panel_spacing", theme.metrics.panelSpacing), 0, 256);
    theme.metrics.panelBorder = std::clamp(
        jsonInt(metrics, "panel_border", theme.metrics.panelBorder), 0, 32);
    theme.metrics.chartHeight =
        std::clamp(jsonInt(metrics, "chart_height", theme.metrics.chartHeight), 1, 512);
    theme.metrics.chartGridLines = std::clamp(
        jsonInt(metrics, "chart_grid_lines", theme.metrics.chartGridLines), 0, 32);
    theme.metrics.chartGridWidth = std::clamp(
        jsonInt(metrics, "chart_grid_width", theme.metrics.chartGridWidth), 1, 4);
    theme.metrics.iconWidth =
        std::clamp(jsonInt(metrics, "panel_icon_size", theme.metrics.iconWidth), 8, 32);
    int meterSource = jsonInt(metrics, "meter_height", 0);
    if (meterSource <= 0)
        meterSource = jsonInt(metrics, "krell_height", 8);
    theme.metrics.meterHeight = slimMeterHeight(meterSource);

    // ---- surfaces --------------------------------------------------------
    const QJsonObject images = root.value(QStringLiteral("images")).toObject();
    const QJsonObject surfaces = root.value(QStringLiteral("surfaces")).toObject();

    if (surfaces.contains(QStringLiteral("panel_bg"))) {
        const QJsonObject object = surfaces.value(QStringLiteral("panel_bg")).toObject();
        if (auto surface = objectSurface(object, SurfaceMode::Stretch))
            theme.surfaces.panel = std::move(*surface);
    } else if (auto ref = imageRef(images.value(QStringLiteral("panel_bg")))) {
        theme.surfaces.panel = surfaceFrom(*ref);
    }

    if (auto ref = imageRef(images.value(QStringLiteral("krell_track"))))
        theme.surfaces.meterTrack = surfaceFrom(*ref);

    if (auto ref = imageRef(images.value(QStringLiteral("krell")))) {
        ThemeSurface surface = surfaceFrom(*ref);
        surface.mode = SurfaceMode::Stretch;
        surface.frames = ref->frames;
        theme.surfaces.meterIndicator = std::move(surface);
    }

    if (surfaces.contains(QStringLiteral("chart_bg"))) {
        if (auto surface = objectSurface(surfaces.value(QStringLiteral("chart_bg")).toObject(),
                                         SurfaceMode::Stretch))
            theme.surfaces.chart = std::move(*surface);
    } else if (auto ref = imageRef(images.value(QStringLiteral("chart_bg")))) {
        theme.surfaces.chart = surfaceFrom(*ref);
    }

    // krellix keeps the banner opt-in: a `panel_bg_top` surface alone draws
    // nothing, and both strip metrics live under `metrics`.
    const int topStrip = std::clamp(jsonInt(metrics, "top_strip_height", 0), 0, 512);
    if (topStrip > 0 && surfaces.contains(QStringLiteral("panel_bg_top"))) {
        if (auto surface = objectSurface(
                surfaces.value(QStringLiteral("panel_bg_top")).toObject(), SurfaceMode::Stretch)) {
            ThemeTopBanner banner;
            banner.surface = std::move(*surface);
            banner.height = topStrip;
            banner.keepAspect = jsonBool(metrics, "top_strip_keep_aspect", false);
            theme.surfaces.top = std::move(banner);
            caveats.insert("the top banner collapses when the bar is too short for it");
        }
    }

    // Per-panel backgrounds share the same ThemeSurface representation and
    // resolve before the generic panel surface at paint time.
    const auto xerotopPanelKind = [](const QString &source) -> std::string {
        if (source == QLatin1String("host") || source == QLatin1String("clock"))
            return "header";
        if (source == QLatin1String("mem")) return "memory";
        if (source == QLatin1String("proc")) return "top";
        if (source == QLatin1String("cpu") || source == QLatin1String("net") ||
            source == QLatin1String("disk") || source == QLatin1String("uptime") ||
            source == QLatin1String("battery") || source == QLatin1String("sensors"))
            return source.toStdString();
        return {};
    };
    // host wins over clock when both are present.
    for (const QString &key : surfaces.keys()) {
        if (!key.startsWith(QLatin1String("panel_bg_")))
            continue;
        const QString sourceKind = key.mid(9);
        // `panel_bg_top` is the leading banner, mapped above, not a panel.
        if (sourceKind == QLatin1String("top"))
            continue;
        const std::string kind = xerotopPanelKind(sourceKind);
        if (kind.empty()) {
            ignored.insert("plugin-only panel kinds");
            continue;
        }
        if (kind == "header" && sourceKind == QLatin1String("clock") &&
            surfaces.contains(QStringLiteral("panel_bg_host")))
            continue;
        if (auto surface = objectSurface(surfaces.value(key).toObject(), SurfaceMode::Stretch))
            theme.surfaces.panelByKind.insert_or_assign(kind, std::move(*surface));
    }

    for (const QString &key : surfaces.keys()) {
        const QJsonObject object = surfaces.value(key).toObject();
        if (object.contains(QStringLiteral("overlays")))
            ignored.insert("surface overlays");
        if (key == QLatin1String("panel_bg") || key == QLatin1String("chart_bg"))
            continue;
        if (key == QLatin1String("panel_bg_top"))
            continue;
        else if (key.startsWith(QLatin1String("panel_bg_")))
            continue;
        else
            ignored.insert("extra surfaces");
    }
    const auto xerotopIconKind = [](const QString &source) -> std::string {
        if (source == QLatin1String("host") || source == QLatin1String("clock"))
            return "header";
        if (source == QLatin1String("mem")) return "memory";
        if (source == QLatin1String("proc")) return "top";
        if (source == QLatin1String("cpu") || source == QLatin1String("net") ||
            source == QLatin1String("disk") || source == QLatin1String("uptime") ||
            source == QLatin1String("battery") || source == QLatin1String("sensors"))
            return source.toStdString();
        return {};
    };
    for (const QString &key : images.keys()) {
        if (key == QLatin1String("panel_bg") || key == QLatin1String("krell_track") ||
            key == QLatin1String("krell") || key == QLatin1String("chart_bg"))
            continue;
        if (key.startsWith(QLatin1String("panel_icon_"))) {
            const std::string kind = xerotopIconKind(key.mid(11));
            if (kind.empty()) {
                ignored.insert("plugin-only panel icons");
            } else if (!(kind == "header" && key == QLatin1String("panel_icon_clock") &&
                         images.contains(QStringLiteral("panel_icon_host")))) {
                if (auto ref = imageRef(images.value(key))) {
                    ThemeSurface icon = surfaceFrom(*ref);
                    icon.mode = SurfaceMode::Stretch;
                    theme.surfaces.panelIcons.insert_or_assign(kind, std::move(icon));
                }
            }
        } else if (key.startsWith(QLatin1String("frame_"))) {
            const QString edge = key.mid(6);
            if (auto ref = imageRef(images.value(key))) {
                ThemeSurface strip = surfaceFrom(*ref);
                if (edge == QLatin1String("top"))
                    theme.surfaces.frameTop = std::move(strip);
                else if (edge == QLatin1String("bottom"))
                    theme.surfaces.frameBottom = std::move(strip);
                else if (edge == QLatin1String("left"))
                    theme.surfaces.frameLeft = std::move(strip);
                else if (edge == QLatin1String("right"))
                    theme.surfaces.frameRight = std::move(strip);
                else
                    ignored.insert("extra frame strips");
            }
        } else {
            ignored.insert("extra images");
        }
    }
    // krellix shadows are role-specific offsets with an RGBA colour. Primary
    // text maps to xerotop values, secondary to labels, and clock to clock.
    const auto importShadow = [&textStyles, &theme](const char *source, const char *target) {
        const QJsonObject style = textStyles.value(QLatin1String(source)).toObject();
        const QJsonObject shadow = style.value(QStringLiteral("shadow")).toObject();
        if (shadow.isEmpty())
            return;
        const QColor shadowColor = jsonColor(shadow.value(QStringLiteral("color")));
        if (!shadowColor.isValid())
            return;
        ThemeTextShadow result;
        // Preserve the source alpha: a fully transparent shadow is a valid
        // explicit setting and must not become opaque during import.
        result.color = shadowColor.name(QColor::HexArgb).toStdString();
        result.x = shadow.value(QStringLiteral("x")).toInt(1);
        result.y = shadow.value(QStringLiteral("y")).toInt(1);
        theme.textShadows.insert_or_assign(target, std::move(result));
    };
    importShadow("text_primary", "value");
    importShadow("text_secondary", "label");
    importShadow("text_clock", "clock");
    if (textStyles.value(QStringLiteral("text_accent")).toObject().contains(QStringLiteral("shadow")) ||
        textStyles.value(QStringLiteral("chart_overlay")).toObject().contains(QStringLiteral("shadow")))
        ignored.insert("text_accent/chart_overlay shadows");
    if (fs::is_regular_file(source / "animation.json", ec))
        ignored.insert("animation.json");

    // ---- assets ----------------------------------------------------------
    std::set<std::string> assets;
    for (const ThemeSurface *surface : theme.surfaces.all()) {
        if (!surface || surface->image.empty())
            continue;
        const std::string &image = surface->image;
        if (!isSafeThemeAssetPath(image)) {
            result.error = "theme.json references an unsafe asset path '" + image + "'";
            return result;
        }
        const fs::path full = fs::weakly_canonical(source / image, ec);
        if (ec || !fs::is_regular_file(full, ec) || !isInside(source, full)) {
            result.error = "theme.json references a missing asset '" + image + "'";
            return result;
        }
        assets.insert(image);
    }

    // ---- write the pack --------------------------------------------------
    fs::create_directories(pack, ec);
    if (ec) {
        result.error = "cannot create theme pack directory";
        return result;
    }
    const auto discard = [&pack]() {
        std::error_code cleanup;
        fs::remove_all(pack, cleanup);
    };
    for (const std::string &relative : assets) {
        const fs::path from = fs::weakly_canonical(source / relative, ec);
        const fs::path to = pack / relative;
        fs::create_directories(to.parent_path(), ec);
        if (ec) {
            discard();
            result.error = "cannot create theme asset directory";
            return result;
        }
        fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            discard();
            result.error = "cannot copy asset '" + relative + "'";
            return result;
        }
    }
    theme.assetDir = pack.string();
    {
        std::ofstream file(pack / "theme.toml", std::ios::binary | std::ios::trunc);
        if (!file) {
            discard();
            result.error = "cannot write theme.toml";
            return result;
        }
        file << toTomlText(theme);
        if (!file) {
            discard();
            result.error = "cannot write theme.toml";
            return result;
        }
    }

    result.ok = true;
    result.notes = joinNotes(ignored);
    result.caveats = joinNotes(caveats);
    return result;
}

} // namespace xerotop
