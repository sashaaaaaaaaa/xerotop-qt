#include "gkrellm_import.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <compare>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>
#include <chrono>
#include <random>

#include <QColor>
#include <QImage>
#include <QImageReader>
#include <QString>
#include <QSize>

#include "config.h"
#include "gkrellm_default_art.h"
#include "theme.h"
#include "theme_import.h"

namespace xerotop {
namespace {

namespace fs = std::filesystem;

/// gkrellmrc is tiny in practice (the corpus maximum is 9.2 KiB); cap it so a
/// malformed source cannot make the prefs process read a huge file.
constexpr std::uintmax_t maxGkrellmrcBytes = 64 * 1024;

bool isInside(const fs::path &base, const fs::path &path) {
    auto baseIt = base.begin();
    auto pathIt = path.begin();
    for (; baseIt != base.end(); ++baseIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *baseIt)
            return false;
    }
    return pathIt != path.end();
}

std::string trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r\n");
    if (begin == std::string_view::npos)
        return {};
    const auto end = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(begin, end - begin + 1));
}

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

bool isSeparator(char c) { return c == ' ' || c == '\t' || c == '=' || c == ':'; }

std::string unquote(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        return std::string(value.substr(1, value.size() - 2));
    return std::string(value);
}

/// Split a gkrellmrc value into whitespace-separated tokens, honouring the
/// double-quoted tokens gkrellm accepts for text colours and strings.
std::vector<std::string> splitQuoted(std::string_view text) {
    std::vector<std::string> tokens;
    std::size_t pos = 0;
    while (pos < text.size()) {
        while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos])))
            ++pos;
        if (pos >= text.size())
            break;
        if (text[pos] == '"') {
            ++pos;
            const std::size_t start = pos;
            while (pos < text.size() && text[pos] != '"')
                ++pos;
            tokens.emplace_back(text.substr(start, pos - start));
            if (pos < text.size())
                ++pos;
        } else {
            const std::size_t start = pos;
            while (pos < text.size() && !std::isspace(static_cast<unsigned char>(text[pos])))
                ++pos;
            tokens.emplace_back(text.substr(start, pos - start));
        }
    }
    return tokens;
}

/// A gkrellm colour is `#rrggbb` or an X11/rgb.txt name. gkrellm rejects a
/// leading `#` on a name, but the corpus contains a few (`#red`), so retry
/// after stripping it.
std::optional<std::string> parseColorToken(std::string_view token) {
    const std::string text = trim(token);
    if (text.empty())
        return std::nullopt;
    QColor color(QString::fromStdString(text));
    if (!color.isValid() && text.front() == '#')
        color = QColor(QString::fromStdString(text.substr(1)));
    if (!color.isValid())
        return std::nullopt;
    return color.name(QColor::HexRgb).toStdString();
}

std::string blendColors(std::string_view left, std::string_view right) {
    const auto [lr, lg, lb] = parseHex(left);
    const auto [rr, rg, rb] = parseHex(right);
    char buffer[8];
    std::snprintf(buffer, sizeof(buffer), "#%02x%02x%02x", (lr + rr) / 2, (lg + rg) / 2,
                  (lb + rb) / 2);
    return buffer;
}

/// `Style<Area> <scope>.<option> = value` after the area and value have been
/// split off. The scope is everything before the last dot, so custom style
/// names remain one token.
struct StyleKey {
    std::string area;
    std::string scope;
    std::string option;

    auto operator<=>(const StyleKey &) const = default;
};

using StyleTable = std::map<StyleKey, std::string>;

struct RcData {
    std::map<std::string, std::string> scalars;
    StyleTable styles;
    std::size_t unparsed = 0;
};

/// GKrellM parses this table in `gkrellm_init_theme()` for every theme, before
/// the theme's own gkrellmrc, so a sparse theme still renders with gkrellm's
/// readable text colours. Copied from `src/config.c:base_theme[]` (the style
/// subset). `default_theme[]` nearby is only used for the built-in no-theme
/// look, so it is not the baseline an imported theme inherits.
constexpr const char *gkrellmBaseTheme[] = {
    "StyleChart *.border = 0,0,0,0",
    "StyleChart *.margins = 0,0,0,0",
    "StyleChart *.font = normal_font",
    "StyleChart *.alt_font = small_font",
    "StyleChart *.textcolor = #efd097 #000000 shadow",
    "StyleChart *.alt_textcolor = #c0c0c0 #181818 shadow",

    "StylePanel *.border = 0,0,2,1",
    "StylePanel *.font = normal_font",
    "StylePanel *.alt_font = normal_font",
    "StylePanel *.textcolor = white #000000 shadow",
    "StylePanel *.alt_textcolor = #d8e0c8 #000000 shadow",
    "StylePanel *.label_position = 50",
    "StylePanel *.margins = 1,1,2,2",
    "StylePanel *.krell_yoff = 0",
    "StylePanel *.krell_x_hot = 3",
    "StylePanel *.krell_depth = 4",

    "StyleMeter *.border = 3,3,3,2",
    "StyleMeter *.font = normal_font",
    "StyleMeter *.alt_font = small_font",
    "StyleMeter *.textcolor = #ffeac4 #000000 shadow",
    "StyleMeter *.alt_textcolor = wheat #000000 shadow",
    "StyleMeter *.label_position = 50",
    "StyleMeter *.margins = 2,2,2,2",
    "StyleMeter *.krell_yoff = 1",
    "StyleMeter *.krell_x_hot = -1",
    "StyleMeter *.krell_depth = 1",

    // These carry gkrellm's override flag, so a theme's `*` line cannot
    // replace them; an exact theme line still can.
    "StyleMeter apm.bottom_margin = 2",
    "StyleMeter mail.krell_depth = 15",
    "StyleMeter mail.krell_yoff = 0",
    "StyleMeter mail.krell_x_hot = -1",
    "StyleMeter mail.label_position = 70",
    "StyleChart net.alt_font = small_font",
};

struct TextStyle {
    std::string color;
    std::string shadow;
    bool shadowEffect = false;
};

std::optional<TextStyle> parseTextStyle(const std::string &value) {
    const std::vector<std::string> tokens = splitQuoted(value);
    if (tokens.size() < 3)
        return std::nullopt;
    const auto color = parseColorToken(tokens[0]);
    if (!color)
        return std::nullopt;
    TextStyle style;
    style.color = *color;
    style.shadowEffect = lower(tokens[2]) == "shadow";
    if (style.shadowEffect) {
        const auto shadow = parseColorToken(tokens[1]);
        if (shadow)
            style.shadow = *shadow;
        else
            style.shadowEffect = false;
    }
    return style;
}

void parseStyleLine(const std::string &areaName, const std::string &value, RcData &data) {
    const std::string area = lower(areaName);
    if (area != "stylechart" && area != "stylepanel" && area != "stylemeter") {
        ++data.unparsed;
        return;
    }

    std::size_t pos = 0;
    while (pos < value.size() && !isSeparator(value[pos]))
        ++pos;
    const std::string scopeOption = value.substr(0, pos);
    while (pos < value.size() && isSeparator(value[pos]))
        ++pos;
    const std::string optionValue = trim(std::string_view(value).substr(pos));
    const std::size_t dot = scopeOption.rfind('.');
    if (scopeOption.empty() || optionValue.empty() || dot == std::string::npos || dot == 0 ||
        dot + 1 >= scopeOption.size()) {
        ++data.unparsed;
        return;
    }

    StyleKey key;
    key.area = area;
    key.scope = lower(scopeOption.substr(0, dot));
    key.option = lower(scopeOption.substr(dot + 1));
    // gkrellm ignores a textcolour line unless it has a colour, a shadow
    // colour and an effect, so a bad line must not mask the base entry.
    if ((key.option == "textcolor" || key.option == "alt_textcolor") &&
        !parseTextStyle(optionValue)) {
        ++data.unparsed;
        return;
    }
    data.styles.insert_or_assign(std::move(key), optionValue);
}

/// GKrellM's `set_string`/`set_integer` hooks normally configure plugins. Only
/// the old colour keys this importer maps are lifted out; unrelated hooks are
/// ignored rather than counted as unparsed noise.
bool isMappedHookKey(std::string_view key) {
    static const std::set<std::string> keys = {
        "cpu_nice_color",      "cpu_nice_grid_color", "label_color",
        "meter_color",         "alt1_color",          "alt2_color",
        "time_color",          "label_draw_effect",   "label_shadow_color",
        "meter_draw_effect",   "meter_shadow_color",  "time_draw_effect",
        "time_shadow_color",
    };
    return keys.contains(std::string(key));
}

/// Values xerotop can represent as a Krell meter. `none` is a plain slider;
/// everything else draws a bar-style Krell, with `-scaled` noted separately.
bool isKrellBarMode(std::string_view value) {
    const std::string mode = lower(trim(value));
    return mode == "left" || mode == "left-scaled" || mode == "right" ||
           mode == "right-scaled" || mode == "bar-mode" || mode == "bar-mode-scaled";
}

bool isSupportedKrellExpand(std::string_view value) {
    return lower(trim(value)) == "none" || isKrellBarMode(value);
}

void parseRcLine(std::string_view raw, RcData &data) {
    const std::string line = trim(raw);
    if (line.empty() || line.front() == '#')
        return;

    std::size_t pos = 0;
    while (pos < line.size() && !isSeparator(line[pos]))
        ++pos;
    const std::string key = line.substr(0, pos);
    if (key.empty()) {
        ++data.unparsed;
        return;
    }
    while (pos < line.size() && isSeparator(line[pos]))
        ++pos;
    const std::string value = trim(std::string_view(line).substr(pos));
    if (value.empty()) {
        ++data.unparsed;
        return;
    }

    if (key.starts_with("Style")) {
        parseStyleLine(key, value, data);
        return;
    }
    if (key == "set_string" || key == "set_integer") {
        const std::vector<std::string> tokens = splitQuoted(value);
        if (tokens.size() < 2)
            return;
        const std::string hook = lower(tokens.front());
        if (!isMappedHookKey(hook))
            return;
        data.scalars.insert_or_assign(hook, unquote(tokens[1]));
        return;
    }
    data.scalars.insert_or_assign(lower(key), unquote(value));
}

/// Resolves a style entry the way gkrellm does after parsing: its base table
/// and the theme's gkrellmrc write into the same per-monitor style entries, and
/// a monitor's own line always wins over a `*` line, whichever file it came
/// from. A theme's exact line overwrites the base exact line because it is
/// parsed later.
class GkrellmStyles {
public:
    GkrellmStyles() {
        for (const char *line : gkrellmBaseTheme)
            parseRcLine(line, base);
    }

    void applyTheme(RcData data) { theme = std::move(data); }

    std::optional<std::string> value(std::string_view area, std::string_view scope,
                                     std::string_view option) const {
        const StyleKey exact{lower(area), lower(scope), lower(option)};
        if (const auto it = theme.styles.find(exact); it != theme.styles.end())
            return it->second;
        if (const auto it = base.styles.find(exact); it != base.styles.end())
            return it->second;
        const StyleKey global{exact.area, "*", exact.option};
        if (const auto it = theme.styles.find(global); it != theme.styles.end())
            return it->second;
        if (const auto it = base.styles.find(global); it != base.styles.end())
            return it->second;
        return std::nullopt;
    }

    /// A value written by the theme itself, before GKrellM's base table is
    /// considered. Used to decide whether a legacy scalar may act as a fallback.
    std::optional<std::string> themeValue(std::string_view area, std::string_view scope,
                                          std::string_view option) const {
        const StyleKey key{lower(area), lower(scope), lower(option)};
        if (const auto it = theme.styles.find(key); it != theme.styles.end())
            return it->second;
        const StyleKey global{key.area, "*", key.option};
        if (const auto it = theme.styles.find(global); it != theme.styles.end())
            return it->second;
        return std::nullopt;
    }

    bool hasThemeStyle(std::string_view area, std::string_view scope,
                       std::string_view option) const {
        return themeValue(area, scope, option).has_value();
    }

    const RcData &themeData() const { return theme; }

private:
    RcData base;
    RcData theme;
};

std::optional<std::string> scalarColor(const RcData &data, std::string_view key) {
    const auto it = data.scalars.find(lower(key));
    if (it == data.scalars.end())
        return std::nullopt;
    return parseColorToken(it->second);
}

bool scalarBool(const RcData &data, std::string_view key, bool fallback = false) {
    const auto it = data.scalars.find(lower(key));
    if (it == data.scalars.end())
        return fallback;
    const std::string value = lower(trim(it->second));
    return value == "1" || value == "true" || value == "on" || value == "yes";
}

std::optional<int> parseInt(std::string_view text) {
    const std::string value = trim(text);
    if (value.empty())
        return std::nullopt;
    char *end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str())
        return std::nullopt;
    return static_cast<int>(std::clamp(parsed, -100000L, 100000L));
}

std::optional<int> scalarInt(const RcData &data, std::string_view key) {
    const auto it = data.scalars.find(lower(key));
    if (it == data.scalars.end())
        return std::nullopt;
    return parseInt(it->second);
}

std::optional<std::string> scalarString(const RcData &data, std::string_view key) {
    const auto it = data.scalars.find(lower(key));
    if (it == data.scalars.end())
        return std::nullopt;
    return it->second;
}

std::vector<int> parseIntList(std::string_view value) {
    std::string text(value);
    std::replace(text.begin(), text.end(), ',', ' ');
    std::istringstream input(text);
    std::vector<int> out;
    int number = 0;
    while (input >> number)
        out.push_back(number);
    return out;
}

std::optional<std::array<int, 4>> parseBorder(const std::optional<std::string> &value) {
    if (!value)
        return std::nullopt;
    const std::vector<int> parts = parseIntList(*value);
    if (parts.size() != 4)
        return std::nullopt;
    return std::array<int, 4>{parts[0], parts[1], parts[2], parts[3]};
}

void applyPalette(Theme &theme, const GkrellmStyles &styles) {
    const auto textStyle = [&styles](const char *area, const char *scope, const char *option) {
        const auto value = styles.value(area, scope, option);
        return value ? parseTextStyle(*value) : std::nullopt;
    };

    const auto panelText = textStyle("StylePanel", "*", "textcolor");
    const auto chartText = textStyle("StyleChart", "*", "textcolor");
    const auto meterText = textStyle("StyleMeter", "*", "textcolor");
    const auto panelAlt = textStyle("StylePanel", "*", "alt_textcolor");
    const auto meterAlt = textStyle("StyleMeter", "*", "alt_textcolor");
    const auto clockText = textStyle("StyleMeter", "clock", "textcolor");

    if (panelText)
        theme.label = panelText->color;
    else if (chartText)
        theme.label = chartText->color;

    if (meterText)
        theme.foreground = meterText->color;
    else if (panelText)
        theme.foreground = panelText->color;

    if (meterAlt)
        theme.muted = meterAlt->color;
    else if (panelAlt)
        theme.muted = panelAlt->color;

    if (clockText)
        theme.clock = clockText->color;
    else if (meterText)
        theme.clock = meterText->color;
    else if (panelText)
        theme.clock = panelText->color;

    // 0.x themes predate Style* lines. Apply their scalars only where the theme
    // provides no modern text style for that role, so GKrellM's base/Style*
    // resolution still wins for every theme that uses it.
    const auto &rc = styles.themeData();
    const auto legacy = [&rc](const char *key) { return scalarColor(rc, key); };
    if (const auto color = legacy("label_color");
        color && !styles.hasThemeStyle("StylePanel", "*", "textcolor") &&
        !styles.hasThemeStyle("StyleChart", "*", "textcolor"))
        theme.label = *color;
    if (const auto color = legacy("meter_color");
        color && !styles.hasThemeStyle("StyleMeter", "*", "textcolor") &&
        !styles.hasThemeStyle("StylePanel", "*", "textcolor"))
        theme.foreground = *color;
    const bool hasModernAlt =
        styles.hasThemeStyle("StyleMeter", "*", "alt_textcolor") ||
        styles.hasThemeStyle("StylePanel", "*", "alt_textcolor") ||
        styles.hasThemeStyle("StyleChart", "*", "alt_textcolor");
    if (!hasModernAlt) {
        if (const auto color = legacy("alt1_color"))
            theme.muted = *color;
        else if (const auto color = legacy("alt2_color"))
            theme.muted = *color;
    }
    if (const auto color = legacy("time_color");
        color && !styles.hasThemeStyle("StyleMeter", "clock", "textcolor") &&
        !styles.hasThemeStyle("StyleMeter", "*", "textcolor") &&
        !styles.hasThemeStyle("StylePanel", "*", "textcolor"))
        theme.clock = *color;

    const auto addShadow = [&theme](const char *role, const TextStyle *style) {
        if (!style || !style->shadowEffect || style->shadow.empty())
            return;
        theme.textShadows.insert_or_assign(
            role, ThemeTextShadow{.color = style->shadow, .x = 1, .y = 1});
    };
    addShadow("label", panelText ? &*panelText : (chartText ? &*chartText : nullptr));
    addShadow("value", meterText ? &*meterText : (panelText ? &*panelText : nullptr));
    addShadow("clock", clockText ? &*clockText : (meterText ? &*meterText : nullptr));

    // 0.x shadow scalars replace GKrellM's base shadow, but a modern Style*
    // shadow written by the theme still wins.
    const auto themeShadow = [&styles](const char *area, const char *scope,
                                       const char *option) {
        const auto value = styles.themeValue(area, scope, option);
        const auto parsed = value ? parseTextStyle(*value) : std::nullopt;
        return parsed && parsed->shadowEffect && !parsed->shadow.empty();
    };
    const auto legacyShadow = [&theme, &rc](const char *role, const char *effectKey,
                                             const char *colorKey, bool modern) {
        if (modern)
            return;
        const auto effect = scalarString(rc, effectKey);
        if (!effect)
            return;
        const std::string value = lower(trim(*effect));
        if (value != "shadow" && value != "1" && value != "true" && value != "on" &&
            value != "yes")
            return;
        if (const auto color = scalarColor(rc, colorKey))
            theme.textShadows.insert_or_assign(
                role, ThemeTextShadow{.color = *color, .x = 1, .y = 1});
    };
    const bool panelShadow = themeShadow("StylePanel", "*", "textcolor");
    const bool meterShadow = themeShadow("StyleMeter", "*", "textcolor");
    legacyShadow("label", "label_draw_effect", "label_shadow_color",
                 panelShadow || themeShadow("StyleChart", "*", "textcolor"));
    legacyShadow("value", "meter_draw_effect", "meter_shadow_color",
                 meterShadow || panelShadow);
    legacyShadow("clock", "time_draw_effect", "time_shadow_color",
                 themeShadow("StyleMeter", "clock", "textcolor") || meterShadow || panelShadow);
}

/// Map GKrellM's heading placement and chart text colours. The base theme
/// centres every heading (`label_position = 50`) and draws readings on the
/// chart, so an imported pack gets the same defaults through the new theme
/// keys; old packs without them keep xerotop's historical layout.
void applyTextLayout(Theme &theme, const GkrellmStyles &styles) {
    const auto styleInt = [&styles](const char *area, const char *scope, const char *option) {
        const auto value = styles.value(area, scope, option);
        return value ? parseInt(*value) : std::nullopt;
    };
    // Prefer a theme-written global value across areas. GKrellM's base table
    // always has a panel/meter position, so consulting it first would hide a
    // theme that only sets `StyleChart *.label_position`.
    const auto themePosition = [&styles](const char *area) {
        const auto value = styles.themeValue(area, "*", "label_position");
        return value ? parseInt(*value) : std::nullopt;
    };
    auto position = themePosition("StylePanel");
    if (!position)
        position = themePosition("StyleMeter");
    if (!position)
        position = themePosition("StyleChart");
    if (!position)
        position = styleInt("StylePanel", "*", "label_position");
    if (!position)
        position = styleInt("StyleMeter", "*", "label_position");
    if (position)
        theme.headingPosition = std::clamp(*position, 0, 100);

    const auto panelYoff = styleInt("StylePanel", "*", "label_yoff");
    const auto meterYoff = styleInt("StyleMeter", "*", "label_yoff");
    if (const auto yoff = panelYoff ? panelYoff : meterYoff)
        theme.headingYoff = std::clamp(*yoff, 0, 64);

    const auto textStyle = [&styles](const char *option) {
        const auto value = styles.value("StyleChart", "*", option);
        return value ? parseTextStyle(*value) : std::nullopt;
    };
    if (const auto chartText = textStyle("textcolor"))
        theme.chartText = chartText->color;
    if (const auto chartAlt = textStyle("alt_textcolor"))
        theme.chartTextAlt = chartAlt->color;
    theme.chartTextOverlay = true;
}


struct FoundImage {
    std::string relative;
    QSize size;
};

/// Resolve `name` in `subdir` (or the theme root when `subdir` is empty), trying
/// the image extensions GKrellM accepts. A missing image is normal (gkrellm
/// falls back to its built-in art), but an existing candidate that escapes the
/// theme or does not decode is reported through `error` when the caller imports
/// it. A lookup stays inside its subdirectory; GKrellM's fallback from a missing
/// per-monitor image to the root `*` list head is applied by the caller.
/// For an alternative variant (variant > 0), `name_<variant>` is preferred and
/// the base name is used as fallback, matching gkrellm's alternative assets.
QSize imageSize(const fs::path &path) {
    QImageReader reader(QString::fromStdString(path.string()));
    QSize size = reader.size();
    if (size.isValid())
        return size;
    const QImage image = reader.read();
    return image.size();
}

std::optional<FoundImage> findImage(const fs::path &source, const std::string &subdir,
                                    const std::string &name, std::string *error = nullptr,
                                    int variant = 0) {
    std::string deferredError;
    const fs::path dir(subdir);
    std::vector<std::string> names;
    if (variant > 0)
        names.push_back(name + "_" + std::to_string(variant));
    names.push_back(name);
    for (const std::string &candidateName : names) {
        for (const char *extension : {".png", ".jpg", ".xpm", ".gif"}) {
            const fs::path relative =
                dir.empty() ? fs::path(candidateName + extension)
                            : dir / (candidateName + extension);
            const fs::path candidate = source / relative;
            std::error_code errorCode;
            if (!fs::is_regular_file(candidate, errorCode))
                continue;
            const fs::path canonical = fs::weakly_canonical(candidate, errorCode);
            if (errorCode || !isInside(source, canonical)) {
                if (deferredError.empty())
                    deferredError = "image escapes the theme directory: " +
                                    relative.generic_string();
                continue;
            }
            QImageReader reader(QString::fromStdString(canonical.string()));
            reader.setDecideFormatFromContent(true);
            if (!reader.canRead()) {
                if (deferredError.empty())
                    deferredError = "cannot decode image: " + relative.generic_string();
                continue;
            }
            QSize size = reader.size();
            if (size.isEmpty()) {
                const QImage probe = reader.read();
                if (probe.isNull()) {
                    if (deferredError.empty())
                        deferredError = "cannot decode image: " + relative.generic_string();
                    continue;
                }
                size = probe.size();
            }
            return FoundImage{relative.generic_string(), size};
        }
    }
    if (error && !deferredError.empty())
        *error = deferredError;
    return std::nullopt;
}

struct ImageSample {
    QColor color;
    /// Alpha-weighted mean alpha, 0..1.
    double alpha = 1.0;
};

std::optional<ImageSample> sampleImage(const fs::path &source, const std::string &relative) {
    QImageReader reader(QString::fromStdString((source / relative).string()));
    reader.setDecideFormatFromContent(true);
    QImage image = reader.read();
    if (image.isNull())
        return std::nullopt;
    if (image.width() > 64 || image.height() > 64)
        image = image.scaled(64, 64, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    image = image.convertToFormat(QImage::Format_ARGB32);

    double sumAlpha = 0.0;
    double sumRed = 0.0;
    double sumGreen = 0.0;
    double sumBlue = 0.0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor pixel = image.pixelColor(x, y);
            const double alpha = pixel.alphaF();
            sumAlpha += alpha;
            sumRed += pixel.redF() * alpha;
            sumGreen += pixel.greenF() * alpha;
            sumBlue += pixel.blueF() * alpha;
        }
    }
    const double count = static_cast<double>(image.width()) * image.height();
    if (count <= 0.0)
        return std::nullopt;
    if (sumAlpha <= 0.0)
        return ImageSample{QColor(0, 0, 0), 0.0};
    return ImageSample{QColor::fromRgbF(sumRed / sumAlpha, sumGreen / sumAlpha, sumBlue / sumAlpha),
                       sumAlpha / count};
}

/// Mean colour of a GKrellM art asset, when the image is readable and has
/// visible pixels. Used for textured traces and the CPU nice series.
std::optional<std::string> sampleImageColor(const fs::path &source, const std::string &subdir,
                                            const char *name, int variant = 0) {
    const auto found = findImage(source, subdir, name, nullptr, variant);
    if (!found)
        return std::nullopt;
    const auto sample = sampleImage(source, found->relative);
    if (!sample || sample->alpha <= 0.0)
        return std::nullopt;
    return sample->color.name(QColor::HexRgb).toStdString();
}

std::optional<std::string> sampleDataColor(const fs::path &source, const char *name,
                                           int variant = 0) {
    // gkrellm draws chart traces by sampling these textured data images; there
    // is no single solid colour. A mean sample gives a representative colour
    // for xerotop's solid traces (far better than the cyan base default).
    return sampleImageColor(source, {}, name, variant);
}

void applyGraphColors(Theme &theme, const RcData &data, const fs::path &source,
                      int variant = 0) {
    const auto in = scalarColor(data, "chart_in_color");
    const auto out = scalarColor(data, "chart_out_color");
    const auto inData = in ? std::nullopt : sampleDataColor(source, "data_in", variant);
    const auto outData = out ? std::nullopt : sampleDataColor(source, "data_out", variant);
    // gkrellm resolves missing colours against its base theme (src/config.c);
    // prefer an explicit scalar, then the theme's data texture colour, then the
    // base default (not xerotop's palette).
    const std::string inColor = in ? *in : inData.value_or("#10d3d3");
    const std::string outColor = out ? *out : outData.value_or("#f4ac4a");
    theme.green = inColor;
    theme.cyan = inColor;
    theme.amber = outColor;
    theme.red = outColor;
    // GKrellM's CPU nice series has its own art/colour. xerotop paints that
    // series from `violet`, so use it when the theme supplies one; the blend of
    // the two chart colours stays the fallback for older themes.
    const auto niceArt = sampleImageColor(source, "cpu", "nice", variant);
    const auto niceScalar = scalarColor(data, "cpu_nice_color");
    theme.violet = niceArt ? *niceArt
                           : (niceScalar ? *niceScalar : blendColors(inColor, outColor));
    theme.ledOn = lightenHex(inColor, 0.10);
    // gkrellm fills the area under the plot solid; xerotop's default 0.35 is a
    // lighter look that would wash out the imported chart colours.
    theme.graph.fillOpacity = 1.0;
    // GKrellM draws the plot in a second texture where it crosses grid lines.
    // Use the configured colour, or sample the grid data texture when present.
    const auto gridColor = [&](const char *key, const char *texture) {
        if (const auto scalar = scalarColor(data, key))
            return *scalar;
        return sampleDataColor(source, texture, variant).value_or(std::string());
    };
    if (const std::string gridIn = gridColor("chart_in_color_grid", "data_in_grid");
        !gridIn.empty())
        theme.graph.inGridColor = gridIn;
    if (const std::string gridOut = gridColor("chart_out_color_grid", "data_out_grid");
        !gridOut.empty())
        theme.graph.outGridColor = gridOut;
}
/// gkrellm monitor directories in mapping order and the xerotop panel kind each
/// one feeds. `net`/`inet` and `clock`/`host` share a kind; the earlier entry
/// wins, so net art beats inet art and clock art beats host art.
struct MonitorArt {
    const char *kind;
    const char *dir;
    const char *fallback;
    bool chart;
};

constexpr MonitorArt kMonitorArt[] = {
    {"cpu", "cpu", nullptr, true},        {"memory", "mem", nullptr, false},
    {"top", "proc", nullptr, true},       {"disk", "disk", nullptr, true},
    {"net", "net", "inet", true},         {"sensors", "sensors", nullptr, false},
    {"uptime", "uptime", nullptr, false}, {"battery", "apm", nullptr, false},
    {"mail", "mail", nullptr, false},     {"header", "clock", "host", false},
    {"volume", "volume", nullptr, false},
};

/// GKrellM images with a compiled-in fallback that applies to every theme.
/// `Base` entries come from base_theme_piximages[] with a non-null XPM;
/// `Inline` entries are loaded by a monitor with its own XPM. The target is
/// the xerotop surface/kind that can receive the art; a null target is kept as
/// a note only, so the pack does not grow unused images. Everything else in
/// the embedded default tree is default-theme-only and must not be inherited
/// by a custom theme.
enum class GkrellmFallbackKind { Base, Inline };

struct FallbackArt {
    const char *relative;
    const char *target;
    GkrellmFallbackKind kind;
};

constexpr FallbackArt kAlwaysFallbackArt[] = {
    {"frame_top.png", "frame_top", GkrellmFallbackKind::Base},
    {"frame_bottom.png", "frame_bottom", GkrellmFallbackKind::Base},
    {"frame_left.png", "frame_left", GkrellmFallbackKind::Base},
    {"frame_right.png", "frame_right", GkrellmFallbackKind::Base},
    {"bg_chart.png", "chart", GkrellmFallbackKind::Base},
    {"bg_grid.png", "grid", GkrellmFallbackKind::Base},
    {"bg_panel.png", "panel", GkrellmFallbackKind::Base},
    {"bg_meter.png", "meter_panel", GkrellmFallbackKind::Base},
    {"decal_alarm.png", nullptr, GkrellmFallbackKind::Base},
    {"decal_warn.png", nullptr, GkrellmFallbackKind::Base},
    {"decal_misc.png", nullptr, GkrellmFallbackKind::Base},
    {"decal_button.png", nullptr, GkrellmFallbackKind::Base},
    {"krell_panel.png", "global_krell", GkrellmFallbackKind::Base},
    {"krell_meter.png", "meter_krell", GkrellmFallbackKind::Base},
    {"krell_slider.png", "volume", GkrellmFallbackKind::Base},
    {"krell_mini.png", nullptr, GkrellmFallbackKind::Base},
    {"mail/krell_mail.png", "mail", GkrellmFallbackKind::Base},
    {"net/decal_net_leds.png", "net_leds", GkrellmFallbackKind::Inline},
    {"timer/decal_timer_button.png", nullptr, GkrellmFallbackKind::Inline},
    {"mail/decal_mail.png", nullptr, GkrellmFallbackKind::Inline},
    {"mem/krell_cache.png", nullptr, GkrellmFallbackKind::Inline},
    {"mem/krell_buffers.png", nullptr, GkrellmFallbackKind::Inline},
};

std::optional<std::string> fallbackRelative(const std::string &subdir,
                                            const std::string &name) {
    for (const char *extension : {".png", ".xpm"}) {
        const std::string rel = (fs::path(subdir) / (name + extension)).generic_string();
        const auto allowed = std::find_if(
            std::begin(kAlwaysFallbackArt), std::end(kAlwaysFallbackArt),
            [&rel](const FallbackArt &art) { return rel == art.relative; });
        if (allowed != std::end(kAlwaysFallbackArt) && gkrellmDefaultResource(rel))
            return rel;
    }
    return std::nullopt;
}

std::optional<FoundImage> findArt(const fs::path &source, const std::string &subdir,
                                  const std::string &name, std::string *error,
                                  int variant = 0) {
    std::string deferred;
    auto found = findImage(source, subdir, name, &deferred, variant);
    if (!found && !deferred.empty() && error)
        *error = deferred;
    return found;
}

/// Copy an embedded GKrellM default image into the imported pack when the
/// source theme omits it. Returns the pack-relative path on success.
std::optional<std::string> copyDefaultArt(const fs::path &packDir, const std::string &subdir,
                                          const std::string &name,
                                          std::set<std::string> & /*assets*/) {
    const auto fallback = fallbackRelative(subdir, name);
    if (!fallback)
        return std::nullopt;
    const auto bytes = gkrellmDefaultResource(*fallback);
    if (!bytes)
        return std::nullopt;
    // Normalize to a png asset name in the pack.
    const std::string outRel = (fs::path(subdir) / (name + ".png")).generic_string();
    const fs::path out = packDir / fs::path(outRel);
    std::error_code ec;
    fs::create_directories(out.parent_path(), ec);
    if (ec)
        return std::nullopt;
    const QImage image = QImage::fromData(*bytes);
    if (image.isNull())
        return std::nullopt;
    if (!image.save(QString::fromStdString(out.string()), "PNG"))
        return std::nullopt;
    // File is already in the pack; do NOT add to `assets` (that set is copied
    // from the source theme directory).
    return outRel;
}

/// Resolve a theme image, falling back to GKrellM's compiled-in base art when
/// the source genuinely omits it. An existing but invalid/escaping image is a
/// hard error and must not be replaced by a fallback.
std::optional<FoundImage> resolveArt(const fs::path &source, const fs::path &packDir,
                                     const std::string &subdir, const std::string &name,
                                     int variant, std::string *error,
                                     std::set<std::string> &fallbackNotes,
                                     bool allowFallback) {
    std::string deferred;
    if (auto found = findArt(source, subdir, name, &deferred, variant))
        return found;
    if (!deferred.empty()) {
        if (error) {
            *error = deferred;
            return std::nullopt;
        }
        // The caller opted out of this candidate's error (a non-image file
        // occupying a GKrellM name), so treat the slot as missing.
    }
    if (!allowFallback)
        return std::nullopt;
    std::set<std::string> ignoredAssets;
    const auto rel = copyDefaultArt(packDir, subdir, name, ignoredAssets);
    if (!rel)
        return std::nullopt;
    fallbackNotes.insert(*rel);
    return FoundImage{*rel, imageSize(packDir / *rel)};
}

/// Sample an image that may be owned by the source theme or copied in as a
/// fallback. Colour sampling must follow the resolved art either way.
std::optional<ImageSample> sampleArt(const fs::path &source, const fs::path &packDir,
                                     const FoundImage &image) {
    std::error_code ec;
    if (fs::is_regular_file(source / image.relative, ec))
        return sampleImage(source, image.relative);
    return sampleImage(packDir, image.relative);
}

/// A monitor image plus the style scope (`cpu`, `mem`, `host`, ...) it belongs
/// to; the scope selects the border and transparency gkrellm would use.
struct ScopedImage {
    FoundImage image;
    std::string scope;
    bool meter = false;
};

std::optional<ScopedImage> findMonitorPanel(const fs::path &source, const MonitorArt &monitor,
                                            std::string *error, int variant = 0) {
    for (const char *dir : {monitor.dir, monitor.fallback}) {
        if (!dir)
            continue;
        if (monitor.chart) {
            if (auto found = findArt(source, dir, "bg_panel", error, variant))
                return ScopedImage{*found, dir, false};
        } else {
            if (auto found = findArt(source, dir, "bg_meter", error, variant))
                return ScopedImage{*found, dir, true};
            if (auto found = findArt(source, dir, "bg_panel", error, variant))
                return ScopedImage{*found, dir, true};
        }
        if (error && !error->empty())
            return std::nullopt;
    }
    return std::nullopt;
}

std::optional<ScopedImage> findMonitorChart(const fs::path &source, std::string *error,
                                            int variant = 0) {
    for (const MonitorArt &monitor : kMonitorArt) {
        if (!monitor.chart)
            continue;
        for (const char *dir : {monitor.dir, monitor.fallback}) {
            if (!dir)
                continue;
            if (auto found = findArt(source, dir, "bg_chart", error, variant))
                return ScopedImage{*found, dir, false};
            if (error && !error->empty())
                return std::nullopt;
        }
    }
    return std::nullopt;
}

std::optional<ScopedImage> findMonitorKrell(const fs::path &source, std::string *error,
                                            int variant = 0, bool chartMonitors = false) {
    // Prefer the CPU monitor krell for the global indicator (the horizontal CPU
    // bar uses it); fall back to other monitors of the requested class.
    auto scan = [&](bool cpuOnly) -> std::optional<ScopedImage> {
        for (const MonitorArt &monitor : kMonitorArt) {
            if (monitor.chart != chartMonitors)
                continue;
            const bool isCpu = std::string_view(monitor.dir) == "cpu";
            if (cpuOnly != isCpu)
                continue;
            for (const char *dir : {monitor.dir, monitor.fallback}) {
                if (!dir)
                    continue;
                if (auto found = findArt(source, dir, "krell", error, variant))
                    return ScopedImage{*found, dir, true};
                if (error && !error->empty())
                    return std::nullopt;
            }
        }
        return std::nullopt;
    };
    if (auto cpu = scan(true))
        return cpu;
    return scan(false);
}

/// True when a theme carries per-kind art that the single global surface
/// cannot represent; the importer then reports the collapse.
bool hasMonitorChart(const fs::path &source) {
    for (const MonitorArt &monitor : kMonitorArt) {
        if (!monitor.chart)
            continue;
        for (const char *dir : {monitor.dir, monitor.fallback}) {
            if (dir && findImage(source, dir, "bg_chart"))
                return true;
        }
    }
    return false;
}

/// Whether gkrellm would show the desktop through the whole area instead of its
/// art. Any non-zero `transparency` clears the area first; only 2 then stamps the
/// art back through the image's own mask, at full opacity, which painting the
/// image with its alpha already reproduces (src/winops-x11.c).
bool hidesArt(const GkrellmStyles &styles, std::string_view area, std::string_view scope) {
    const auto value = styles.value(area, scope, "transparency");
    const int mode = value ? parseInt(*value).value_or(0) : 0;
    return mode != 0 && mode != 2;
}

ThemeSurface imageSurface(const FoundImage &image,
                          const std::optional<std::array<int, 4>> &border) {
    ThemeSurface surface;
    surface.image = image.relative;
    // gkrellm stretches art without a border, so a zero slice reproduces it;
    // paintNineSlice() with all-zero edges draws one stretched pixmap.
    surface.mode = SurfaceMode::NineSlice;
    surface.slice = 0;
    if (border) {
        // gkrellm borders are left,right,top,bottom.
        surface.sliceLeft = (*border)[0];
        surface.sliceRight = (*border)[1];
        surface.sliceTop = (*border)[2];
        surface.sliceBottom = (*border)[3];
    }
    return surface;
}

/// gkrellm's panel margins are its only equivalent to the panel padding: the
/// mean of left, right, top and bottom. `margins` sets all four, the old
/// `margin` sets left and right, and each side can also be set on its own. The
/// base theme only uses `margins`, so any of the narrower keys is the theme's.
int panelPaddingFor(const GkrellmStyles &styles) {
    std::array<int, 4> sides{}; // left, right, top, bottom
    if (const auto value = styles.value("StylePanel", "*", "margins")) {
        const std::vector<int> numbers = parseIntList(*value);
        std::copy_n(numbers.begin(), std::min(numbers.size(), sides.size()), sides.begin());
    }
    const auto side = [&styles](const char *option) -> std::optional<int> {
        const auto value = styles.value("StylePanel", "*", option);
        return value ? parseInt(*value) : std::nullopt;
    };
    if (const auto both = side("margin"))
        sides[0] = sides[1] = *both;
    const std::array<const char *, 4> keys = {"left_margin", "right_margin", "top_margin",
                                              "bottom_margin"};
    for (std::size_t i = 0; i < sides.size(); ++i) {
        if (const auto one = side(keys[i]))
            sides[i] = *one;
    }
    const int total = sides[0] + sides[1] + sides[2] + sides[3];
    return std::clamp(static_cast<int>(std::lround(total / 4.0)), 0, 12);
}

/// A GKrellM theme at its natural width: GKrellM's own fresh user config draws
/// a 100 px chart, but a theme designed wider than that should be suggested at
/// its own `chart_width_ref`. Side frames sit outside the chart, and the wider
/// of the panel's horizontal margins is the room its labels need.
std::optional<int> suggestBarThickness(const fs::path &source, const RcData &data,
                                       const GkrellmStyles &styles) {
    constexpr int gkrellmDefaultChartWidth = 100;
    const int reference = scalarInt(data, "chart_width_ref").value_or(60);
    const int chart = std::max(gkrellmDefaultChartWidth, reference);

    const auto frameWidth = [&](const char *name, const char *key) {
        if (const auto override = scalarInt(data, key); override && *override > 0)
            return *override;
        if (const auto found = findImage(source, {}, name, nullptr, 0))
            return found->size.width();
        for (const char *ext : {".png", ".xpm"}) {
            const auto bytes = gkrellmDefaultResource(std::string(name) + ext);
            if (!bytes)
                continue;
            const QImage image = QImage::fromData(*bytes);
            if (!image.isNull())
                return image.width();
        }
        return 0;
    };
    const auto horizontalMargins = [&](const char *area) {
        const auto margins = parseBorder(styles.value(area, "*", "margins"));
        return margins ? std::clamp((*margins)[0] + (*margins)[1], 0, 24) : 0;
    };
    const int margins = horizontalMargins("StylePanel");
    return std::clamp(chart + frameWidth("frame_left", "frame_left_width") +
                          frameWidth("frame_right", "frame_right_width") + margins,
                      20, 600);
}

/// Keep a GKrellM theme's own credit text with the imported pack. Only small,
/// non-executable text files at the source root are copied; a bad file is
/// skipped and reported rather than failing the import.
void copyCreditFiles(const fs::path &source, const fs::path &pack,
                     std::set<std::string> &notes) {
    constexpr std::uintmax_t maxCreditBytes = 64 * 1024;
    const auto wanted = [](const std::string &name) {
        const std::string file = lower(name);
        return file.starts_with("readme") || file.starts_with("copying") ||
               file.starts_with("license") || file.ends_with(".txt");
    };

    std::error_code error;
    fs::directory_iterator it(source, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (!it->is_regular_file(typeError) || !wanted(it->path().filename().string()))
            continue;
        const fs::path canonical = fs::weakly_canonical(it->path(), typeError);
        if (typeError || !isInside(source, canonical)) {
            notes.insert("unsafe credit files skipped");
            continue;
        }
        const std::uintmax_t size = fs::file_size(canonical, typeError);
        if (typeError) {
            notes.insert("unreadable credit files skipped");
            continue;
        }
        if (size > maxCreditBytes) {
            notes.insert("oversized credit files skipped");
            continue;
        }
        const fs::file_status status = fs::status(canonical, typeError);
        if (typeError ||
            (status.permissions() & (fs::perms::owner_exec | fs::perms::group_exec |
                                     fs::perms::others_exec)) != fs::perms::none) {
            notes.insert("executable credit files skipped");
            continue;
        }
        const fs::path credits = pack / "credits";
        fs::create_directories(credits, typeError);
        if (typeError) {
            notes.insert("credit files skipped");
            break;
        }
        fs::copy_file(canonical, credits / it->path().filename(),
                      fs::copy_options::overwrite_existing, typeError);
        if (typeError)
            notes.insert("credit files skipped");
    }
}

void applyArtwork(Theme &theme, const fs::path &source, const fs::path &packDir,
                  const GkrellmStyles &styles,
                  std::set<std::string> &assets, std::set<std::string> &notes,
                  std::string *error, int variant = 0) {
    const auto keep = [&assets, &source](const FoundImage &image) {
        // Only copy assets that exist in the source theme. Default GKrellM
        // fallbacks are generated directly into the pack and must not be copied.
        std::error_code ec;
        if (std::filesystem::exists(source / image.relative, ec))
            assets.insert(image.relative);
    };
    const auto failed = [error]() { return error && !error->empty(); };
    std::set<std::string> fallbackNotes;

    // GKrellM's root images are the `*` list heads. A theme may omit any of
    // them; the compiled-in base image then fills the slot.
    auto rootPanel =
        resolveArt(source, packDir, {}, "bg_panel", variant, error, fallbackNotes, true);
    if (failed())
        return;
    auto rootMeter =
        resolveArt(source, packDir, {}, "bg_meter", variant, error, fallbackNotes, true);
    if (failed())
        return;
    auto rootChart =
        resolveArt(source, packDir, {}, "bg_chart", variant, error, fallbackNotes, true);
    if (failed())
        return;
    auto rootGrid =
        resolveArt(source, packDir, {}, "bg_grid", variant, error, fallbackNotes, true);
    if (failed())
        return;
    // Probe krell_panel without failing the import: some themes carry a
    // non-image file with this name. The other krells are ordinary images.
    auto rootPanelKrell = resolveArt(source, packDir, {}, "krell_panel", variant, nullptr,
                                     fallbackNotes, true);
    auto rootKrellMeter = resolveArt(source, packDir, {}, "krell_meter", variant, error,
                                     fallbackNotes, true);
    if (failed())
        return;
    const auto sliderKrell = resolveArt(source, packDir, {}, "krell_slider", variant, error,
                                        fallbackNotes, true);
    if (failed())
        return;

    // gkrellm has no window-background key, so the artwork is the only source
    // for the bar, chart and grid backgrounds.
    if (rootPanel) {
        // Art that is mostly see-through leaves the desktop behind the text in
        // gkrellm, so its visible pixels say nothing about the background.
        if (const auto sample = sampleArt(source, packDir, *rootPanel);
            sample && sample->alpha >= 0.5) {
            theme.background = sample->color.name(QColor::HexRgb).toStdString();
        }
    }
    if (rootChart) {
        if (const auto sample = sampleArt(source, packDir, *rootChart)) {
            theme.graphBackground = sample->color.name(QColor::HexRgb).toStdString();
            theme.graphBackgroundOpacity = std::clamp(sample->alpha, 0.0, 1.0);
        }
    }
    if (rootGrid) {
        // Keep the sampled colour for packs whose artwork is missing, but carry
        // the strip itself: GKrellM stretches `bg_grid` across the chart and
        // stamps it at every grid row, which a flat QPen line cannot reproduce.
        ThemeSurface grid = imageSurface(*rootGrid, std::nullopt);
        grid.mode = SurfaceMode::Stretch;
        theme.surfaces.grid = std::move(grid);
        keep(*rootGrid);
        if (const auto sample = sampleArt(source, packDir, *rootGrid)) {
            theme.graph.gridColor = sample->color.name(QColor::HexRgb).toStdString();
            theme.graph.gridOpacity = std::clamp(sample->alpha, 0.0, 1.0);
            theme.metrics.chartGridLines = 4;
        }
        // GKrellM scales the grid image to at most two rows high, whatever the
        // source image's natural height.
        theme.metrics.chartGridWidth = std::clamp(rootGrid->size.height(), 1, 2);
        // GKrellM's default mode draws top/bottom lines; mode 1 suppresses them.
        const auto mode = scalarInt(styles.themeData(), "bg_grid_mode");
        theme.graph.gridTopBottom = !mode || *mode != 1;
    }

    // Frames are the one surface with a thickness override: gkrellm lets a
    // theme render a strip slimmer than its image. The same override applies to
    // the compiled-in base frame when the theme omits the strip.
    const auto frame = [&](const char *name, const char *borderKey, const char *thicknessKey,
                           std::optional<ThemeSurface> &target) {
        if (failed())
            return;
        const auto found = resolveArt(source, packDir, {}, name, variant, error, fallbackNotes,
                                      true);
        if (!found || failed())
            return;
        ThemeSurface surface =
            imageSurface(*found, parseBorder(scalarString(styles.themeData(), borderKey)));
        const auto thickness = scalarInt(styles.themeData(), thicknessKey);
        if (thickness && *thickness > 0)
            surface.thickness = *thickness;
        target = std::move(surface);
        keep(*found);
    };
    frame("frame_top", "frame_top_border", "frame_top_height", theme.surfaces.frameTop);
    frame("frame_bottom", "frame_bottom_border", "frame_bottom_height",
          theme.surfaces.frameBottom);
    frame("frame_left", "frame_left_border", "frame_left_width", theme.surfaces.frameLeft);
    frame("frame_right", "frame_right_border", "frame_right_width", theme.surfaces.frameRight);

    // Generic chart-panel art, then per-monitor overrides. Meter monitors use
    // bg_meter for their whole panel; chart monitors use bg_panel.
    if (rootPanel && !hidesArt(styles, "StylePanel", "*")) {
        theme.surfaces.panel =
            imageSurface(*rootPanel, parseBorder(styles.value("StylePanel", "*", "border")));
        keep(*rootPanel);
    }

    for (const MonitorArt &monitor : kMonitorArt) {
        if (failed())
            return;
        auto panel = findMonitorPanel(source, monitor, error, variant);
        if (failed())
            return;
        bool meter = panel ? panel->meter : true;
        std::string scope = panel ? panel->scope : monitor.dir;
        if (!panel && rootMeter && !monitor.chart) {
            // Root meter art is the `*` list head for meter panels.
            panel = ScopedImage{*rootMeter, monitor.dir, true};
            meter = true;
            scope = monitor.dir;
        } else if (!panel && rootPanel && monitor.chart) {
            // Chart panels use bg_panel, whose list head is the root image (or
            // the compiled-in base panel when the theme has neither).
            panel = ScopedImage{*rootPanel, monitor.dir, false};
            meter = false;
            scope = monitor.dir;
        }
        if (!panel)
            continue;

        const std::string_view area = meter ? "StyleMeter" : "StylePanel";
        if (hidesArt(styles, area, scope))
            continue;
        theme.surfaces.panelByKind.insert_or_assign(
            monitor.kind,
            imageSurface(panel->image, parseBorder(styles.value(area, scope, "border"))));
        keep(panel->image);
    }

    // One global chart surface: the root art wins; otherwise the first mapped
    // chart kind with art is used and the collapse is reported.
    const auto chart =
        rootChart ? std::optional<ScopedImage>(ScopedImage{*rootChart, "*", false})
                  : findMonitorChart(source, error, variant);
    if (failed())
        return;
    if (chart && !hidesArt(styles, "StyleChart", chart->scope)) {
        theme.surfaces.chart = imageSurface(
            chart->image, parseBorder(styles.value("StyleChart", chart->scope, "border")));
        keep(chart->image);
    }
    if (hasMonitorChart(source))
        notes.insert("per-kind chart art");

    // GKrellM draws traces by texturing the data_in/out images. Import them as
    // chart fill textures (tiled at native size); the sampled/explicit colours
    // remain the series colour and fallback when no texture is present.
    {
        bool importedData = false;
        std::string dataError;
        const auto dataIn = findArt(source, {}, "data_in", &dataError, variant);
        if (!dataError.empty()) {
            notes.insert("unreadable data textures");
        } else if (dataIn) {
            theme.surfaces.chartIn = imageSurface(*dataIn, std::nullopt);
            keep(*dataIn);
            importedData = true;
        }
        std::string dataOutError;
        const auto dataOut = findArt(source, {}, "data_out", &dataOutError, variant);
        if (!dataOutError.empty()) {
            notes.insert("unreadable data textures");
        } else if (dataOut) {
            theme.surfaces.chartOut = imageSurface(*dataOut, std::nullopt);
            keep(*dataOut);
            importedData = true;
        }
        if (importedData)
            notes.erase("data textures");
    }

    // GKrellM uses chart-panel krell art for the global (CPU) bar: a
    // per-monitor `krell` (cpu first), then the root `krell_panel` list head,
    // then the compiled-in base panel krell. `krell_meter` is only for meters.
    std::optional<ScopedImage> indicator =
        findMonitorKrell(source, error, variant, true /*chartMonitors*/);
    if (failed())
        return;
    if (!indicator) {
        auto rootPanelKrell = resolveArt(source, packDir, {}, "krell_panel", variant,
                                         nullptr, fallbackNotes, true);
        if (rootPanelKrell)
            indicator = ScopedImage{*rootPanelKrell, "*", true};
    }
    if (indicator) {
        // CPU draws its krell in the panel style (src/cpu.c:849), so its depth
        // and expand come from StylePanel, not StyleMeter.
        int depth = 1;
        if (const auto value = styles.value("StylePanel", indicator->scope, "krell_depth")) {
            if (const auto parsed = parseInt(*value))
                depth = std::clamp(*parsed, 1, 1000);
        }
        const auto expandValue = styles.value("StylePanel", indicator->scope, "krell_expand");
        const std::string expand = expandValue ? lower(trim(*expandValue)) : std::string();
        theme.meter.style = isKrellBarMode(expand) ? MeterStyle::Krell : MeterStyle::Slider;
        if (expand.ends_with("-scaled"))
            notes.insert("scaled krell");

        ThemeSurface krell;
        krell.image = indicator->image.relative;
        krell.mode = SurfaceMode::Stretch;
        krell.frames = depth;
        krell.frameAxis = FrameAxis::Vertical;
        theme.surfaces.meterIndicator = std::move(krell);
        keep(indicator->image);

        const int frameHeight = std::max(1, indicator->image.size.height() / depth);
        theme.metrics.meterHeight = std::clamp(frameHeight, 2, 48);
    }

    // Meter indicators: a monitor's own `krell` wins; mail also accepts
    // `krell_mail`; the root `krell_meter` list head fills the remaining slots,
    // including the compiled-in base meter when the theme has none.
    bool hasPerKindKrellArt = false;
    bool hasVolumeKrell = false;
    for (const MonitorArt &monitor : kMonitorArt) {
        if (monitor.chart)
            continue;
        if (failed())
            return;
        std::optional<FoundImage> found;
        std::string scope = monitor.dir;
        auto tryImage = [&](const char *dir, const char *name) {
            if (!dir || found)
                return;
            found = findArt(source, dir, name, error, variant);
            if (error && !error->empty())
                return;
            if (found)
                scope = dir;
        };
        auto tryDir = [&](const char *dir) { tryImage(dir, "krell"); };
        tryDir(monitor.dir);
        if (failed())
            return;
        if (!found && monitor.fallback)
            tryDir(monitor.fallback);
        if (failed())
            return;
        if (!found && std::string_view(monitor.kind) == "mail") {
            // GKrellM's mail panel has its own compiled-in krell fallback.
            auto mailKrell = resolveArt(source, packDir, "mail", "krell_mail", variant, error,
                                        fallbackNotes, true);
            if (failed())
                return;
            if (mailKrell) {
                found = *mailKrell;
                scope = "mail";
            }
        }
        if (failed())
            return;
        // Xerotop heuristic (not GKrellM behavior): sensor rows are rendered as
        // meters like memory. If a theme customizes mem/krell but ships no
        // sensors/krell, reuse the memory meter krell for sensors.
        if (!found && std::string_view(monitor.kind) == "sensors")
            tryDir("mem");
        if (failed())
            return;
        if (!found)
            continue;
        hasPerKindKrellArt = true;
        if (std::string_view(monitor.kind) == "volume")
            hasVolumeKrell = true;
        int depth = 1;
        if (const auto value = styles.value("StyleMeter", scope, "krell_depth")) {
            if (const auto parsed = parseInt(*value))
                depth = std::clamp(*parsed, 1, 1000);
        }
        const auto expandValue = styles.value("StyleMeter", scope, "krell_expand");
        const std::string expand = expandValue ? lower(trim(*expandValue)) : std::string();
        if (expand.ends_with("-scaled"))
            notes.insert("scaled krell");
        ThemeSurface krell;
        krell.image = found->relative;
        krell.mode = SurfaceMode::Stretch;
        krell.frames = depth;
        krell.frameAxis = FrameAxis::Vertical;
        theme.surfaces.meterIndicatorByKind.insert_or_assign(monitor.kind, std::move(krell));
        keep(*found);
    }
    // Root krell_meter is the default for meter panels without their own krell.
    // Do not assign it globally: chart panels use krell_panel/base art.
    if (rootKrellMeter) {
        int depth = 1;
        if (const auto value = styles.value("StyleMeter", "*", "krell_depth")) {
            if (const auto parsed = parseInt(*value))
                depth = std::clamp(*parsed, 1, 1000);
        }
        const auto expandValue = styles.value("StyleMeter", "*", "krell_expand");
        const std::string expand = expandValue ? lower(trim(*expandValue)) : std::string();
        if (expand.ends_with("-scaled"))
            notes.insert("scaled krell");
        for (const MonitorArt &monitor : kMonitorArt) {
            if (monitor.chart)
                continue;
            if (theme.surfaces.meterIndicatorByKind.contains(monitor.kind))
                continue;
            ThemeSurface krell;
            krell.image = rootKrellMeter->relative;
            krell.mode = SurfaceMode::Stretch;
            krell.frames = depth;
            krell.frameAxis = FrameAxis::Vertical;
            theme.surfaces.meterIndicatorByKind.insert_or_assign(monitor.kind, std::move(krell));
        }
        keep(*rootKrellMeter);
    }
    // GKrellM's volume panel has its own krell_slider style, so it wins over the
    // generic krell_meter list head unless the theme has volume/krell art.
    if (!hasVolumeKrell && sliderKrell) {
        int depth = 1;
        if (const auto parsed = scalarInt(styles.themeData(), "krell_slider_depth"))
            depth = std::clamp(*parsed, 1, 1000);
        const auto expandValue = scalarString(styles.themeData(), "krell_slider_expand");
        const std::string expand = expandValue ? lower(trim(*expandValue)) : std::string();
        if (expand.ends_with("-scaled"))
            notes.insert("scaled krell");
        ThemeSurface krell;
        krell.image = sliderKrell->relative;
        krell.mode = SurfaceMode::Stretch;
        krell.frames = depth;
        krell.frameAxis = FrameAxis::Vertical;
        theme.surfaces.meterIndicatorByKind.insert_or_assign("volume", std::move(krell));
        keep(*sliderKrell);
    }
    if (hasPerKindKrellArt || rootKrellMeter)
        notes.insert("per-kind krell art");

    if (theme.surfaces.panel || theme.surfaces.meterIndicator ||
        !theme.surfaces.panelByKind.empty() ||
        !theme.surfaces.meterIndicatorByKind.empty()) {
        // The krell floats on the imported art instead of a painted track.
        theme.meter.trackOpacity = 0.0;
    }

    // Net LEDs are a 4-frame vertical sprite stencilled into each net panel.
    // GKrellM falls back to its built-in decal when a theme omits it.
    auto netLeds = resolveArt(source, packDir, "net", "decal_net_leds", variant, error,
                              fallbackNotes, true);
    if (failed())
        return;
    if (netLeds) {
        ThemeSurface leds;
        leds.image = netLeds->relative;
        leds.mode = SurfaceMode::Stretch;
        leds.frames = 4;
        leds.frameAxis = FrameAxis::Vertical;
        theme.surfaces.netLeds = std::move(leds);
        keep(*netLeds);
        // GKrellM's theme defaults are 3/6/-3/6 before gkrellmrc is parsed.
        const auto ledValue = [&styles](const char *key, int fallback) {
            return scalarInt(styles.themeData(), key).value_or(fallback);
        };
        theme.metrics.rxLedX = ledValue("rx_led_x", 3);
        theme.metrics.rxLedY = ledValue("rx_led_y", 6);
        theme.metrics.txLedX = ledValue("tx_led_x", -3);
        theme.metrics.txLedY = ledValue("tx_led_y", 6);
    }

    if (!fallbackNotes.empty()) {
        std::string list;
        for (const std::string &relative : fallbackNotes) {
            if (!list.empty())
                list += ", ";
            list += relative;
        }
        notes.insert("default gkrellm art: " + list);
    }

    theme.metrics.panelPadding = panelPaddingFor(styles);
}

bool hasImageFile(const fs::path &directory) {
    std::error_code error;
    fs::directory_iterator it(directory, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (!it->is_regular_file(typeError))
            continue;
        const std::string extension = lower(it->path().extension().string());
        if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
            extension == ".xpm" || extension == ".gif")
            return true;
    }
    return false;
}

bool isImageExtension(const fs::path &path) {
    const std::string extension = lower(path.extension().string());
    return extension == ".png" || extension == ".jpg" || extension == ".jpeg" ||
           extension == ".xpm" || extension == ".gif";
}

/// Only files GKrellM would actually load count as active art. Backups such as
/// `data_in.png.old` or `gkrellmrc~` are deliberately ignored.
bool activeImagePrefixIn(const fs::path &directory, std::string_view prefix, int variant) {
    std::error_code error;
    fs::directory_iterator it(directory, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (!it->is_regular_file(typeError) || !isImageExtension(it->path()))
            continue;
        const std::string stem = it->path().stem().string();
        if (!stem.starts_with(prefix))
            continue;
        const std::string rest = stem.substr(prefix.size());
        if (rest.empty() || variant <= 0)
            return true;
        const std::string suffix = "_" + std::to_string(variant);
        if (rest == suffix || rest.ends_with(suffix))
            return true;
        // A plain base name is also active for every alternative.
        bool otherVariant = false;
        for (int i = 1; i <= 20; ++i) {
            if (rest.ends_with("_" + std::to_string(i))) {
                otherVariant = true;
                break;
            }
        }
        if (!otherVariant)
            return true;
    }
    return false;
}

bool hasActiveImagePrefix(const fs::path &root, std::string_view prefix, int variant) {
    if (activeImagePrefixIn(root, prefix, variant))
        return true;
    std::error_code error;
    fs::directory_iterator it(root, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (it->is_directory(typeError) && activeImagePrefixIn(it->path(), prefix, variant))
            return true;
    }
    return false;
}

bool hasActiveImageFile(const fs::path &source, const std::string &subdir,
                        const std::string &name, int variant) {
    std::vector<std::string> names;
    if (variant > 0)
        names.push_back(name + "_" + std::to_string(variant));
    names.push_back(name);
    for (const std::string &candidate : names) {
        for (const char *extension : {".png", ".jpg", ".jpeg", ".xpm", ".gif"}) {
            std::error_code error;
            const fs::path path = source / subdir / (candidate + extension);
            if (fs::is_regular_file(path, error))
                return true;
        }
    }
    return false;
}

bool hasScalarPrefix(const RcData &data, std::string_view prefix) {
    return std::any_of(data.scalars.begin(), data.scalars.end(),
                       [prefix](const auto &entry) { return entry.first.starts_with(prefix); });
}

bool hasStyleOption(const RcData &data, std::string_view optionPrefix) {
    return std::any_of(data.styles.begin(), data.styles.end(), [optionPrefix](const auto &entry) {
        return entry.first.option.starts_with(optionPrefix);
    });
}

std::set<std::string> collectNotes(const fs::path &source, const RcData &data,
                                  bool includeAlternativesNote = true, int variant = 0) {
    // `data` is parsed only from the active base/alternative rc files; art
    // checks below likewise use only names GKrellM would load for `variant`.
    std::set<std::string> notes;

    std::error_code fontError;
    if (hasScalarPrefix(data, "large_font") || hasScalarPrefix(data, "normal_font") ||
        hasScalarPrefix(data, "small_font") || hasStyleOption(data, "font") ||
        hasStyleOption(data, "alt_font") || fs::is_directory(source / "font", fontError)) {
        notes.insert("fonts (obsolete since gkrellm 2.2)");
    }
    if (includeAlternativesNote) {
        if (const auto alternatives = scalarInt(data, "theme_alternatives");
            alternatives && *alternatives > 0) {
            notes.insert("theme alternatives");
        }
    }
    // `data_in`/`data_out` are imported as chart fill surfaces, so absence of a
    // note here means they worked; applyArtwork reports unreadable textures.
    if (hasActiveImageFile(source, {}, "bg_separator", variant))
        notes.insert("bg_separator");
    if (hasActiveImagePrefix(source, "decal_", variant))
        notes.insert("decals");
    if (hasActiveImagePrefix(source, "button_", variant))
        notes.insert("buttons");
    if (hasActiveImagePrefix(source, "spacer_", variant) || hasScalarPrefix(data, "spacer_"))
        notes.insert("spacers");
    if (hasActiveImagePrefix(source, "cap_", variant) || data.scalars.contains("cap_images_off"))
        notes.insert("cap images");
    // Panel/meter krell art is imported; only placement and slider layout are
    // still unrepresented.
    if (data.scalars.contains("krell_slider_x_hot") ||
        std::any_of(data.styles.begin(), data.styles.end(), [](const auto &entry) {
            return entry.first.option == "krell_x_hot" ||
                   entry.first.option == "krell_yoff" ||
                   entry.first.option == "krell_left_margin" ||
                   entry.first.option == "krell_right_margin";
        })) {
        notes.insert("krell placement");
    }
    bool unsupportedExpand = false;
    if (const auto expand = scalarString(data, "krell_slider_expand"))
        unsupportedExpand = !isSupportedKrellExpand(*expand);
    if (!unsupportedExpand) {
        unsupportedExpand = std::any_of(data.styles.begin(), data.styles.end(),
                                        [](const auto &entry) {
                                            return entry.first.option == "krell_expand" &&
                                                   !isSupportedKrellExpand(entry.second);
                                        });
    }
    if (unsupportedExpand)
        notes.insert("krell slider layout");
    if (std::any_of(data.scalars.begin(), data.scalars.end(), [](const auto &entry) {
            return entry.first.starts_with("frame_") &&
                   entry.first.find("_overlap") != std::string::npos;
        })) {
        notes.insert("frame overlaps");
    }
    if (std::any_of(data.scalars.begin(), data.scalars.end(), [](const auto &entry) {
            return entry.first.starts_with("frame_") &&
                   (entry.first.find("_chart_") != std::string::npos ||
                    entry.first.find("_panel_") != std::string::npos);
        })) {
        notes.insert("per-area frame borders");
    }
    if (std::any_of(data.scalars.begin(), data.scalars.end(), [](const auto &entry) {
            return entry.first.starts_with("button_") && entry.first.ends_with("_border");
        })) {
        notes.insert("button borders");
    }
    const auto themeScale = scalarInt(data, "theme_scale");
    if (scalarBool(data, "allow_scaling") || (themeScale && *themeScale != 100))
        notes.insert("scaling");
    // `chart_width_ref` feeds the suggested thickness; only the limits and the
    // text-fill policy are unsupported.
    if (data.scalars.contains("chart_width_min") || data.scalars.contains("chart_width_max") ||
        data.scalars.contains("chart_text_no_fill")) {
        notes.insert("chart width limits and text fill");
    }
    // Global label placement is mapped to `heading_position`/`heading_yoff`.
    // Only per-monitor overrides remain unrepresented.
    if (std::any_of(data.styles.begin(), data.styles.end(), [](const auto &entry) {
            return entry.first.scope != "*" &&
                   (entry.first.option == "label_position" ||
                    entry.first.option == "label_yoff");
        })) {
        notes.insert("per-monitor label placement");
    }
    // GKrellM's nice-grid colour/texture has no safe per-series target in the
    // theme schema; report it rather than recolouring every series.
    if (data.scalars.contains("cpu_nice_grid_color") ||
        hasActiveImageFile(source, "cpu", "nice_grid", variant))
        notes.insert("nice grid colours");

    for (const char *kind : {"swap", "fs", "cal", "timer"}) {
        if (hasImageFile(source / kind)) {
            notes.insert("swap/fs/cal/timer art");
            break;
        }
    }

    const std::set<std::string> knownDirectories = {
        "cpu",     "proc", "disk", "inet", "net",    "mem",    "swap",
        "fs",      "sensors", "uptime", "apm", "mail", "clock", "host",
        "cal",     "timer", "volume", "sensor", "font", "sound",
    };
    std::error_code error;
    fs::directory_iterator it(source, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (!it->is_directory(typeError))
            continue;
        const std::string name = it->path().filename().string();
        if (knownDirectories.contains(name) || !hasImageFile(it->path()))
            continue;
        notes.insert("plugin monitors");
        break;
    }

    if (data.unparsed > 0) {
        notes.insert(std::to_string(data.unparsed) +
                     (data.unparsed == 1 ? " unparsed gkrellmrc line"
                                         : " unparsed gkrellmrc lines"));
    }
    return notes;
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

static bool readOneGkrellmrc(const fs::path &source, const std::string &name,
                             std::string *text, std::string *error, bool missingOk) {
    std::error_code ec;
    const fs::path path = source / name;
    if (!fs::exists(path, ec)) {
        if (missingOk)
            return true;
        *error = "cannot inspect " + name;
        return false;
    }
    if (ec) {
        *error = "cannot inspect " + name;
        return false;
    }
    if (!fs::is_regular_file(path, ec)) {
        *error = name + " is not a regular file";
        return false;
    }
    const fs::path canonical = fs::weakly_canonical(path, ec);
    if (ec || !isInside(source, canonical)) {
        *error = name + " escapes the theme directory";
        return false;
    }
    const std::uintmax_t size = fs::file_size(canonical, ec);
    if (ec) {
        *error = "cannot read " + name;
        return false;
    }
    if (size > maxGkrellmrcBytes) {
        *error = name + " is larger than 64 KiB";
        return false;
    }
    std::ifstream input(canonical, std::ios::binary);
    if (!input) {
        *error = "cannot read " + name;
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    *text = buffer.str();
    return true;
}

bool readGkrellmrc(const fs::path &source, std::string *text, std::string *error,
                   int variant = 0) {
    text->clear();
    // GKrellM applies the base gkrellmrc first, then the selected alternative on
    // top (config.c: parse_gkrellmrc(0) then parse_gkrellmrc(alt)). Keep that
    // overlay semantics so alternatives inherit unspecified base values.
    std::string base;
    if (!readOneGkrellmrc(source, "gkrellmrc", &base, error, true))
        return false;
    *text += base;
    if (variant <= 0)
        return true;
    if (!base.empty())
        text->push_back('\n');
    std::string overlay;
    const std::string name = "gkrellmrc_" + std::to_string(variant);
    if (!readOneGkrellmrc(source, name, &overlay, error, true))
        return false;
    if (overlay.empty()) {
        // Missing alternative falls back to the base rc only.
        return true;
    }
    *text += overlay;
    return true;
}

} // namespace

std::vector<std::string> gkrellmFallbackResourcePaths() {
    std::vector<std::string> paths;
    paths.reserve(std::size(kAlwaysFallbackArt));
    for (const FallbackArt &art : kAlwaysFallbackArt)
        paths.emplace_back(art.relative);
    std::sort(paths.begin(), paths.end());
    return paths;
}

std::string gkrellmThemeRoot() {
    std::vector<fs::path> roots;
    roots.emplace_back("/usr/share/gkrellm2/themes");
    if (const char *home = std::getenv("HOME"); home && *home) {
        roots.emplace_back(fs::path(home) / ".gkrellm2" / "themes");
        roots.emplace_back(fs::path(home) / ".themes");
    }
    roots.emplace_back("/usr/local/share/gkrellm2/themes");
    roots.emplace_back("/usr/share/themes");

    for (const fs::path &root : roots) {
        std::error_code ec;
        if (fs::is_directory(root, ec))
            return root.string();
    }
    return "/usr/share/gkrellm2/themes";
}

std::string importedGkrellmThemeName(const std::string &sourceDirectory) {
    fs::path directory(sourceDirectory);
    if (directory.filename().empty())
        directory = directory.parent_path();
    std::string base = directory.filename().string();
    if (base == "gkrellm2")
        base = directory.parent_path().filename().string();
    std::string name = sanitizeThemeName(base);
    if (name.empty())
        name = "gkrellm-theme";
    return name;
}

ThemeImportResult importGkrellmTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName,
                                     const fs::path &destinationRoot) {
    ThemeImportResult result;
    const std::string baseName = preferredName.empty()
                                     ? importedGkrellmThemeName(sourceDirectory)
                                     : preferredName;
    const fs::path outputRoot = destinationRoot.empty() ? themesDir() : destinationRoot;

    std::error_code ec;
    const fs::path source = fs::weakly_canonical(fs::path(sourceDirectory), ec);
    if (sourceDirectory.empty() || ec || !fs::is_directory(source, ec)) {
        result.error = "not a directory: " + sourceDirectory;
        return result;
    }

    if (baseName == "default" || baseName.size() > 64 || !isValidThemeName(baseName)) {
        result.error = "invalid theme name '" + baseName + "'";
        return result;
    }

    // Determine alternatives from the base gkrellmrc (gkrellm reads this there).
    std::string baseText;
    std::string readError;
    if (!readGkrellmrc(source, &baseText, &readError, 0)) {
        result.error = readError;
        return result;
    }
    RcData baseData;
    {
        std::istringstream lines(baseText);
        std::string line;
        while (std::getline(lines, line))
            parseRcLine(line, baseData);
    }
    int alternatives = 0;
    if (const auto value = scalarInt(baseData, "theme_alternatives"); value && *value > 0)
        alternatives = std::min(*value, 20); // cap to avoid runaway
    const std::string baseAuthor = scalarString(baseData, "author").value_or("");
    result.allowScaling = scalarBool(baseData, "allow_scaling", true);
    {
        GkrellmStyles baseStyles;
        baseStyles.applyTheme(baseData);
        result.suggestedThickness = suggestBarThickness(source, baseData, baseStyles);
    }

    // Build variant list: 0 = base, 1..N = alternatives.
    struct Variant { int index; std::string name; };
    std::vector<Variant> variants;
    variants.push_back({0, baseName});
    for (int i = 1; i <= alternatives; ++i)
        variants.push_back({i, baseName + "-" + std::to_string(i)});

    // Collision check up front (no partial writes).
    for (const auto &v : variants) {
        if (v.name == "default" || v.name.size() > 64 || !isValidThemeName(v.name)) {
            result.error = "invalid theme name '" + v.name + "'";
            return result;
        }
        const fs::path pack = outputRoot / v.name;
        const fs::path flat = outputRoot / (v.name + ".toml");
        if (fs::exists(pack, ec) || fs::exists(flat, ec)) {
            result.nameTaken = true;
            result.name = baseName;
            result.error = "a theme named '" + v.name + "' already exists";
            return result;
        }
    }

    std::vector<fs::path> created;
    const auto discardAll = [&created]() {
        std::error_code cleanup;
        for (auto it = created.rbegin(); it != created.rend(); ++it)
            fs::remove_all(*it, cleanup);
    };

    std::set<std::string> notes;
    for (const auto &v : variants) {
        std::string text;
        if (!readGkrellmrc(source, &text, &readError, v.index)) {
            discardAll();
            result.error = readError;
            return result;
        }

        RcData themeData;
        {
            std::istringstream lines(text);
            std::string line;
            while (std::getline(lines, line))
                parseRcLine(line, themeData);
        }

        GkrellmStyles styles;
        styles.applyTheme(std::move(themeData));

        Theme theme = defaultTheme();
        theme.surfaces = ThemeSurfaces{};
        // Descriptive data only: the bar ignores it unless the user enables
        // `[bar] follow_theme_charts` (or sets a panel `graph_scale`).
        theme.graph.scaleProfile = ScaleProfile::Gkrellm;
        const auto author = scalarString(themeData, "author");
        theme.author = author && !author->empty() ? *author : baseAuthor;
        if (v.index > 0) {
            theme.variantOf = baseName;
            if (baseName == "gkrellmdefault") {
                static const char *labels[] = {
                    "Warm text", "Rose text", "Transparent charts",
                    "Warm + transparent", "Rose + transparent"};
                const int li = v.index - 1;
                if (li >= 0 && li < 5)
                    theme.variantLabel = labels[li];
            }
            if (theme.variantLabel.empty())
                theme.variantLabel = "Alternative " + std::to_string(v.index);
        }
        applyPalette(theme, styles);
        applyTextLayout(theme, styles);
        applyGraphColors(theme, styles.themeData(), source, v.index);

        std::set<std::string> vnotes = collectNotes(source, styles.themeData(), false, v.index);
        notes.insert(vnotes.begin(), vnotes.end());
        const fs::path pack = outputRoot / v.name;
        fs::create_directories(pack, ec);
        if (ec) {
            discardAll();
            result.error = "cannot create theme pack directory";
            return result;
        }
        created.push_back(pack);
        if (v.index == 0)
            copyCreditFiles(source, pack, notes);

        std::set<std::string> assets;
        std::string artworkError;
        applyArtwork(theme, source, pack, styles, assets, notes, &artworkError, v.index);
        if (!artworkError.empty()) {
            discardAll();
            result.error = artworkError;
            return result;
        }

        for (const std::string &relative : assets) {
            const fs::path from = fs::weakly_canonical(source / relative, ec);
            const fs::path to = pack / relative;
            if (ec || !fs::is_regular_file(from, ec) || !isInside(source, from)) {
                discardAll();
                result.error = "cannot copy asset '" + relative + "'";
                return result;
            }
            fs::create_directories(to.parent_path(), ec);
            if (ec) {
                discardAll();
                result.error = "cannot create theme asset directory";
                return result;
            }
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                discardAll();
                result.error = "cannot copy asset '" + relative + "'";
                return result;
            }
        }
        // Preserve the source gkrellmrc in the pack (source of truth / credits
        // context) when present.
        for (const std::string &rcName : {std::string("gkrellmrc"),
                                          v.index > 0 ? ("gkrellmrc_" + std::to_string(v.index))
                                                      : std::string()}) {
            if (rcName.empty())
                continue;
            const fs::path from = source / rcName;
            std::error_code rcEc;
            if (!fs::is_regular_file(from, rcEc))
                continue;
            fs::copy_file(from, pack / rcName, fs::copy_options::overwrite_existing, rcEc);
            if (rcEc) {
                discardAll();
                result.error = "cannot copy " + rcName;
                return result;
            }
        }
        theme.assetDir = pack.string();
        {
            std::ofstream file(pack / "theme.toml", std::ios::binary | std::ios::trunc);
            if (!file) {
                discardAll();
                result.error = "cannot write theme.toml";
                return result;
            }
            file << toTomlText(theme);
            if (!file) {
                discardAll();
                result.error = "cannot write theme.toml";
                return result;
            }
        }
    }

    result.ok = true;
    result.name = baseName;
    for (const auto &v : variants)
        result.names.push_back(v.name);
    // Don't report "theme alternatives" as unsupported when we imported them.
    result.notes = joinNotes(notes);
    if (!result.allowScaling)
        result.caveats = "allow_scaling is false: the theme does not scale to other widths";
    return result;
}


static std::string builtinStampName() {
    return std::string(kBuiltinGkrellmPackStampFile);
}

static bool writeBuiltinStamp(const fs::path &packDir, std::string *error) {
    const fs::path path = packDir / builtinStampName();
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) {
        if (error) *error = "cannot write builtin theme stamp";
        return false;
    }
    file << kBuiltinGkrellmPackVersion << "\n";
    if (!file) {
        if (error) *error = "cannot write builtin theme stamp";
        return false;
    }
    return true;
}

int readBuiltinGkrellmPackVersion(const fs::path &packDir) {
    std::error_code ec;
    const fs::path path = packDir / builtinStampName();
    if (!fs::is_regular_file(path, ec))
        return 0;
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return 0;
    int version = 0;
    file >> version;
    if (!file || version <= 0)
        return 0;
    return version;
}

ThemeImportResult importBuiltinGkrellmDefaultTheme(const std::string &preferredName,
                                                   const fs::path &destinationRoot) {
    ThemeImportResult result;
    const std::string baseName = preferredName.empty() ? "gkrellmdefault" : preferredName;
    if (baseName == "default" || baseName.size() > 64 || !isValidThemeName(baseName)) {
        result.error = "invalid theme name '" + baseName + "'";
        return result;
    }

    std::error_code ec;
    const std::filesystem::path tmp =
        std::filesystem::temp_directory_path() /
        ("xerotop-gkrellmdefault-" + std::to_string(static_cast<unsigned long>(std::rand())) +
         "-" + std::to_string(reinterpret_cast<std::uintptr_t>(&result)));
    std::filesystem::remove_all(tmp, ec);
    std::filesystem::create_directories(tmp, ec);
    if (ec) {
        result.error = "cannot create temporary directory";
        return result;
    }
    for (const std::string &rel : gkrellmDefaultResourcePaths()) {
        const auto bytes = gkrellmDefaultResource(rel);
        if (!bytes)
            continue;
        const std::filesystem::path out = tmp / rel;
        std::filesystem::create_directories(out.parent_path(), ec);
        std::ofstream f(out, std::ios::binary | std::ios::trunc);
        f.write(bytes->constData(), bytes->size());
        if (!f) {
            std::filesystem::remove_all(tmp, ec);
            result.error = "cannot write embedded GKrellM default theme";
            return result;
        }
    }
    // Ensure the importer sees a gkrellmrc even if resources are missing.
    if (!std::filesystem::exists(tmp / "gkrellmrc", ec)) {
        std::ofstream f(tmp / "gkrellmrc", std::ios::binary | std::ios::trunc);
        f << "\n";
    }

    result = importGkrellmTheme(tmp.string(), baseName, destinationRoot);
    std::filesystem::remove_all(tmp, ec);
    if (result.ok) {
        for (const std::string &name : result.names) {
            std::string stampError;
            const fs::path pack = (destinationRoot.empty() ? themesDir() : destinationRoot) / name;
            if (!writeBuiltinStamp(pack, &stampError)) {
                // A missing stamp only makes the next launch regenerate; not fatal.
                if (result.notes.empty())
                    result.notes = stampError;
            }
        }
    }
    return result;
}

ThemeImportResult ensureBuiltinGkrellmDefaultTheme(const fs::path &destinationRoot) {
    ThemeImportResult result;
    const fs::path outputRoot = destinationRoot.empty() ? themesDir() : destinationRoot;
    const std::string baseName = "gkrellmdefault";

    // A user's own config theme wins for resolution; but this function only
    // manages the data-dir install location passed as destinationRoot.

    std::error_code ec;
    const fs::path basePack = outputRoot / baseName;
    const bool baseExists = fs::is_regular_file(basePack / "theme.toml", ec);
    if (baseExists && readBuiltinGkrellmPackVersion(basePack) >= kBuiltinGkrellmPackVersion) {
        result.ok = true;
        result.name = baseName;
        result.names = {baseName};
        return result;
    }

    fs::create_directories(outputRoot, ec);
    if (ec) {
        result.error = "cannot create theme directory";
        return result;
    }

    // Build in a staging directory under outputRoot so renames are atomic.
    const auto nonce = std::to_string(
        std::chrono::steady_clock::now().time_since_epoch().count());
    const fs::path staging = outputRoot / (".tmp-builtin-gkrellm-" + nonce);
    fs::remove_all(staging, ec);
    fs::create_directories(staging, ec);
    if (ec) {
        result.error = "cannot create temporary theme directory";
        return result;
    }

    result = importBuiltinGkrellmDefaultTheme(baseName, staging);
    if (!result.ok) {
        fs::remove_all(staging, ec);
        return result;
    }

    // Move each built pack into place. Install alternatives before the base so a
    // crash mid-way leaves the base missing/stale (triggering regeneration) rather
    // than marking a partial install current.
    std::vector<std::string> installOrder = result.names;
    if (installOrder.size() > 1)
        std::rotate(installOrder.begin(), installOrder.begin() + 1, installOrder.end());
    for (const std::string &name : installOrder) {
        const fs::path from = staging / name;
        const fs::path to = outputRoot / name;
        const fs::path backup = outputRoot / (name + ".old-builtin");
        fs::remove_all(backup, ec);
        ec.clear();
        if (fs::exists(to, ec)) {
            fs::rename(to, backup, ec);
            if (ec) {
                // Fallback: remove directly (loses atomicity but avoids stale dir).
                ec.clear();
                fs::remove_all(to, ec);
            }
        }
        ec.clear();
        fs::rename(from, to, ec);
        if (ec) {
            // Try copy as cross-filesystem fallback.
            ec.clear();
            fs::copy(from, to, fs::copy_options::recursive | fs::copy_options::overwrite_existing, ec);
            fs::remove_all(from, ec);
            if (ec) {
                // Restore backup when possible.
                std::error_code restoreEc;
                if (fs::exists(backup, restoreEc) && !fs::exists(to, restoreEc))
                    fs::rename(backup, to, restoreEc);
                fs::remove_all(staging, restoreEc);
                result.ok = false;
                result.error = "cannot install built-in theme '" + name + "'";
                return result;
            }
        }
        fs::remove_all(backup, ec);
    }
    fs::remove_all(staging, ec);

    result.ok = true;
    result.name = baseName;
    return result;
}

} // namespace xerotop
