#include "gkrellm_import.h"

#include <algorithm>
#include <cctype>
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

#include <QColor>
#include <QImageReader>
#include <QString>

#include "config.h"
#include "theme.h"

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

std::optional<int> scalarInt(const RcData &data, std::string_view key) {
    const auto it = data.scalars.find(lower(key));
    if (it == data.scalars.end())
        return std::nullopt;
    const std::string value = trim(it->second);
    if (value.empty())
        return std::nullopt;
    char *end = nullptr;
    const long parsed = std::strtol(value.c_str(), &end, 10);
    if (end == value.c_str())
        return std::nullopt;
    return static_cast<int>(std::clamp(parsed, -100000L, 100000L));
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

    const auto addShadow = [&theme](const char *role, const TextStyle *style) {
        if (!style || !style->shadowEffect || style->shadow.empty())
            return;
        theme.textShadows.insert_or_assign(
            role, ThemeTextShadow{.color = style->shadow, .x = 1, .y = 1});
    };
    addShadow("label", panelText ? &*panelText : (chartText ? &*chartText : nullptr));
    addShadow("value", meterText ? &*meterText : (panelText ? &*panelText : nullptr));
    addShadow("clock", clockText ? &*clockText : (meterText ? &*meterText : nullptr));
}

void applyGraphColors(Theme &theme, const RcData &data) {
    const auto in = scalarColor(data, "chart_in_color");
    const auto out = scalarColor(data, "chart_out_color");
    if (!in && !out)
        return;
    const std::string inColor = in ? *in : *out;
    const std::string outColor = out ? *out : *in;
    theme.green = inColor;
    theme.cyan = inColor;
    theme.amber = outColor;
    theme.red = outColor;
    theme.violet = blendColors(inColor, outColor);
    theme.ledOn = lightenHex(inColor, 0.10);
}

std::optional<std::string> findImage(const fs::path &source, const std::string &subdir,
                                     const std::string &name) {
    std::vector<fs::path> dirs;
    if (!subdir.empty())
        dirs.emplace_back(subdir);
    dirs.emplace_back();

    for (const fs::path &dir : dirs) {
        for (const char *extension : {".png", ".jpg", ".xpm", ".gif"}) {
            const fs::path relative =
                dir.empty() ? fs::path(name + extension) : dir / (name + extension);
            const fs::path candidate = source / relative;
            std::error_code error;
            if (!fs::is_regular_file(candidate, error))
                continue;
            const fs::path canonical = fs::weakly_canonical(candidate, error);
            if (error || !isInside(source, canonical))
                continue;
            QImageReader reader(QString::fromStdString(canonical.string()));
            reader.setDecideFormatFromContent(true);
            if (reader.canRead())
                return relative.generic_string();
        }
    }
    return std::nullopt;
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

bool anyFilePrefixIn(const fs::path &directory, std::string_view prefix) {
    std::error_code error;
    fs::directory_iterator it(directory, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (it->is_regular_file(typeError) &&
            it->path().filename().string().starts_with(prefix))
            return true;
    }
    return false;
}

bool anyFilePrefix(const fs::path &root, std::string_view prefix) {
    if (anyFilePrefixIn(root, prefix))
        return true;
    std::error_code error;
    fs::directory_iterator it(root, error);
    const fs::directory_iterator end;
    for (; !error && it != end; it.increment(error)) {
        std::error_code typeError;
        if (it->is_directory(typeError) && anyFilePrefixIn(it->path(), prefix))
            return true;
    }
    return false;
}

bool hasDecodableArtwork(const fs::path &source) {
    for (const char *name :
         {"bg_panel", "bg_meter", "bg_chart", "krell_meter", "krell_panel", "krell_slider"}) {
        if (findImage(source, {}, name))
            return true;
    }
    for (const char *edge : {"frame_top", "frame_bottom", "frame_left", "frame_right"}) {
        if (findImage(source, {}, edge))
            return true;
    }
    for (const char *kind :
         {"cpu", "proc", "disk", "inet", "net", "mem", "sensors", "uptime", "apm", "mail",
          "clock", "host", "volume"}) {
        for (const char *name : {"bg_panel", "bg_meter", "bg_chart", "krell"}) {
            if (findImage(source, kind, name))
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

std::set<std::string> collectNotes(const fs::path &source, const RcData &data) {
    std::set<std::string> notes;

    if (data.scalars.contains("author"))
        notes.insert("author dropped");
    std::error_code fontError;
    if (hasScalarPrefix(data, "large_font") || hasScalarPrefix(data, "normal_font") ||
        hasScalarPrefix(data, "small_font") || hasStyleOption(data, "font") ||
        hasStyleOption(data, "alt_font") || fs::is_directory(source / "font", fontError)) {
        notes.insert("fonts (obsolete since gkrellm 2.2)");
    }
    if (const auto alternatives = scalarInt(data, "theme_alternatives");
        alternatives && *alternatives > 0) {
        notes.insert("theme alternatives");
    }
    if (anyFilePrefix(source, "data_in") || anyFilePrefix(source, "data_out"))
        notes.insert("data textures");
    if (anyFilePrefix(source, "bg_separator"))
        notes.insert("bg_separator");
    if (anyFilePrefix(source, "decal_"))
        notes.insert("decals");
    if (anyFilePrefix(source, "button_"))
        notes.insert("buttons");
    if (anyFilePrefix(source, "spacer_") || hasScalarPrefix(data, "spacer_"))
        notes.insert("spacers");
    if (anyFilePrefix(source, "cap_") || data.scalars.contains("cap_images_off"))
        notes.insert("cap images");
    if (anyFilePrefix(source, "krell_panel") || anyFilePrefix(source / "cpu", "krell") ||
        anyFilePrefix(source / "proc", "krell") || anyFilePrefix(source / "disk", "krell") ||
        anyFilePrefix(source / "inet", "krell") || anyFilePrefix(source / "net", "krell")) {
        notes.insert("panel krells");
    }
    if (hasScalarPrefix(data, "krell_slider") || hasStyleOption(data, "krell_slider"))
        notes.insert("krell slider settings");
    if (std::any_of(data.scalars.begin(), data.scalars.end(), [](const auto &entry) {
            return entry.first.starts_with("frame_") &&
                   entry.first.find("_overlap") != std::string::npos;
        })) {
        notes.insert("frame overlaps");
    }
    if (std::any_of(data.scalars.begin(), data.scalars.end(), [](const auto &entry) {
            return entry.first.starts_with("button_") && entry.first.ends_with("_border");
        })) {
        notes.insert("button borders");
    }
    if (data.scalars.contains("bg_grid_mode"))
        notes.insert("grid mode");
    const auto themeScale = scalarInt(data, "theme_scale");
    if (scalarBool(data, "allow_scaling") || (themeScale && *themeScale != 100))
        notes.insert("scaling");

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

bool readGkrellmrc(const fs::path &source, std::string *text, std::string *error) {
    std::error_code ec;
    const fs::path path = source / "gkrellmrc";
    if (!fs::exists(path, ec))
        return true;
    if (ec) {
        *error = "cannot inspect gkrellmrc";
        return false;
    }
    if (!fs::is_regular_file(path, ec)) {
        *error = "gkrellmrc is not a regular file";
        return false;
    }
    const fs::path canonical = fs::weakly_canonical(path, ec);
    if (ec || !isInside(source, canonical)) {
        *error = "gkrellmrc escapes the theme directory";
        return false;
    }
    const std::uintmax_t size = fs::file_size(canonical, ec);
    if (ec) {
        *error = "cannot read gkrellmrc";
        return false;
    }
    if (size > maxGkrellmrcBytes) {
        *error = "gkrellmrc is larger than 64 KiB";
        return false;
    }
    std::ifstream input(canonical, std::ios::binary);
    if (!input) {
        *error = "cannot read gkrellmrc";
        return false;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    *text = buffer.str();
    return true;
}

} // namespace

std::string gkrellmThemeRoot() {
    std::vector<fs::path> roots;
    if (const char *home = std::getenv("HOME"); home && *home) {
        roots.emplace_back(fs::path(home) / ".gkrellm2" / "themes");
        roots.emplace_back(fs::path(home) / ".themes");
    }
    roots.emplace_back("/usr/local/share/gkrellm2/themes");
    roots.emplace_back("/usr/share/gkrellm2/themes");
    roots.emplace_back("/usr/share/themes");

    for (const fs::path &root : roots) {
        std::error_code ec;
        if (fs::is_directory(root, ec))
            return root.string();
    }
    return roots.empty() ? std::string() : roots.front().string();
}

std::string importedGkrellmThemeName(const std::string &sourceDirectory) {
    fs::path directory(sourceDirectory);
    if (directory.filename().empty())
        directory = directory.parent_path();
    std::string base = directory.filename().string();
    if (base == "gkrellm2")
        base = directory.parent_path().filename().string();
    std::string name = importedThemeName(base);
    if (name == "krellix-theme")
        name = "gkrellm-theme";
    return name;
}

ThemeImportResult importGkrellmTheme(const std::string &sourceDirectory,
                                     const std::string &preferredName) {
    ThemeImportResult result;
    result.name = preferredName.empty() ? importedGkrellmThemeName(sourceDirectory)
                                        : preferredName;

    std::error_code ec;
    const fs::path source = fs::weakly_canonical(fs::path(sourceDirectory), ec);
    if (sourceDirectory.empty() || ec || !fs::is_directory(source, ec)) {
        result.error = "not a directory: " + sourceDirectory;
        return result;
    }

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

    std::string text;
    std::string readError;
    if (!readGkrellmrc(source, &text, &readError)) {
        result.error = readError;
        return result;
    }

    RcData themeData;
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line))
        parseRcLine(line, themeData);

    GkrellmStyles styles;
    styles.applyTheme(std::move(themeData));

    Theme theme = defaultTheme();
    theme.surfaces = ThemeSurfaces{};
    applyPalette(theme, styles);
    applyGraphColors(theme, styles.themeData());

    std::set<std::string> notes = collectNotes(source, styles.themeData());
    if (hasDecodableArtwork(source))
        notes.insert("artwork surfaces");

    fs::create_directories(pack, ec);
    if (ec) {
        result.error = "cannot create theme pack directory";
        return result;
    }
    const auto discard = [&pack]() {
        std::error_code cleanup;
        fs::remove_all(pack, cleanup);
    };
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
    result.notes = joinNotes(notes);
    return result;
}

} // namespace xerotop
