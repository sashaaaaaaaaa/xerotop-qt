#include "settings_import.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>
#include <utility>

#include "config.h"
#include "panel_kinds.h"

namespace xerotop {
namespace {

std::string trim(std::string_view s) {
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    std::size_t b = s.size();
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return std::string(s.substr(a, b - a));
}

std::string lower(std::string value) {
    for (char &c : value) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return value;
}

bool parseBool(std::string_view v, bool fallback = false) {
    const std::string s = lower(trim(v));
    if (s == "1" || s == "true" || s == "yes" || s == "on") return true;
    if (s == "0" || s == "false" || s == "no" || s == "off") return false;
    return fallback;
}

std::optional<double> parseDouble(std::string_view v) {
    try {
        std::size_t idx = 0;
        const std::string s = trim(v);
        const double d = std::stod(s, &idx);
        if (idx != s.size()) return std::nullopt;
        return d;
    } catch (...) {
        return std::nullopt;
    }
}

std::optional<int> parseInt(std::string_view v) {
    try {
        std::size_t idx = 0;
        const std::string s = trim(v);
        const int n = std::stoi(s, &idx);
        if (idx != s.size()) return std::nullopt;
        return n;
    } catch (...) {
        return std::nullopt;
    }
}

std::unordered_map<std::string, std::unordered_map<std::string, std::string>> parseIni(
    const std::string &text) {
    std::unordered_map<std::string, std::unordered_map<std::string, std::string>> sections;
    std::string section;
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';') continue;
        if (t.front() == '[' && t.back() == ']') {
            section = lower(trim(t.substr(1, t.size() - 2)));
            continue;
        }
        const auto eq = t.find('=');
        if (eq == std::string::npos) continue;
        const std::string key = lower(trim(t.substr(0, eq)));
        const std::string value = trim(t.substr(eq + 1));
        sections[section][key] = value;
    }
    return sections;
}

std::string readFile(const std::string &path, std::string &error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "could not read " + path;
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool isKnownPanelKind(const std::string &kind) {
    for (const auto &k : panelKinds()) {
        if (std::string(k.id) == kind) return true;
    }
    return kind == "wx"; // alias accepted by config
}

std::optional<std::string> mapKrellixMonitor(const std::string &id, std::vector<std::string> &skipped) {
    static const std::unordered_map<std::string, std::string> kMap = {
        {"cpu", "cpu"}, {"mem", "memory"}, {"memory", "memory"}, {"disk", "disk"},
        {"net", "net"}, {"network", "net"}, {"uptime", "uptime"}, {"clock", "clock"},
        {"time", "clock"}, {"sensors", "sensors"}, {"temp", "sensors"}, {"battery", "battery"},
        {"volume", "volume"}, {"brightness", "brightness"}, {"gpu", "gpu"}, {"top", "top"},
        {"mail", "mail"}, {"weather", "wx"}, {"wx", "wx"}, {"tray", "tray"},
        {"taskbar", "tasks"}, {"tasks", "tasks"}, {"keyboard", "keyboard"}, {"host", "header"},
    };
    auto it = kMap.find(id);
    if (it != kMap.end()) return it->second;
    for (const auto &[k, v] : kMap) {
        if (id == k || id.rfind(k + "_", 0) == 0 || id.rfind(k + "-", 0) == 0 ||
            (k.size() < id.size() && id.rfind(k, 0) == 0 &&
             std::isdigit(static_cast<unsigned char>(id[k.size()])))) {
            if (id != k)
                skipped.push_back(id + " (mapped as " + v + "; per-device details not imported)");
            return v;
        }
    }
    skipped.push_back(id + " (no xerotop equivalent)");
    return std::nullopt;
}

std::optional<std::string> mapGkrellmMonitor(const std::string &name,
                                             std::vector<std::string> &skipped) {
    const std::string n = lower(name);
    static const std::unordered_map<std::string, std::string> kMap = {
        {"cpu", "cpu"}, {"proc", "top"}, {"mem", "memory"}, {"disk", "disk"},
        {"net", "net"}, {"inet", "net"}, {"uptime", "uptime"}, {"clock", "clock"},
        {"time", "clock"}, {"sensors", "sensors"}, {"battery", "battery"},
        {"apm", "battery"}, {"mixer", "volume"}, {"volume", "volume"},
        {"mail", "mail"}, {"fs", "disk"}, {"nvidia", "gpu"}, {"host", "header"},
    };
    auto it = kMap.find(n);
    if (it != kMap.end()) return it->second;
    skipped.push_back(name + " (no xerotop equivalent)");
    return std::nullopt;
}

void addPanelGroup(SettingsImportPreview &p) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::PanelList;
    g.name = "Panel list and order";
    g.available = !p.panelKinds.empty();
    g.defaultChecked = false; // lossy/rebuild
    g.lossy = true;
    if (g.available) {
        std::ostringstream ss;
        ss << p.panelKinds.size() << " panel(s): ";
        for (std::size_t i = 0; i < p.panelKinds.size(); ++i) {
            if (i) ss << ", ";
            ss << p.panelKinds[i];
        }
        g.summary = ss.str();
        g.notes.push_back("Replaces panel blocks; panel comments may be lost.");
    } else {
        g.summary = "No known panel list found.";
    }
    p.groups.push_back(std::move(g));
}

void addPlacementGroup(SettingsImportPreview &p) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::BarPlacement;
    g.name = "Bar size and placement";
    g.available = p.floating.has_value() || p.x.has_value() || p.y.has_value() || p.thickness.has_value();
    g.defaultChecked = g.available;
    g.lossy = false;
    if (g.available) {
        std::ostringstream ss;
        bool first = true;
        if (p.thickness) { ss << "thickness=" << *p.thickness; first = false; }
        if (p.floating) { if (!first) ss << ", "; ss << "floating=" << (*p.floating ? "true" : "false"); first = false; }
        if (p.x) { if (!first) ss << ", "; ss << "x=" << *p.x; first = false; }
        if (p.y) { if (!first) ss << ", "; ss << "y=" << *p.y; first = false; }
        g.summary = ss.str();
        g.notes.push_back("Edge policy is not changed.");
    } else {
        g.summary = "No bar placement found.";
    }
    p.groups.push_back(std::move(g));
}

void addChartGridGroup(SettingsImportPreview &p) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::ChartScaling;
    g.name = "Chart grid count";
    g.available = !p.chartGrids.empty();
    g.defaultChecked = false; // opt-in
    g.lossy = false;
    if (g.available) {
        std::ostringstream ss;
        ss << p.chartGrids.size() << " chart(s): ";
        for (std::size_t i = 0; i < p.chartGrids.size(); ++i) {
            if (i) ss << ", ";
            ss << p.chartGrids[i].kind << "=" << p.chartGrids[i].fixedGrids;
        }
        g.summary = ss.str();
        g.notes.push_back("Applied to the first panel of each mapped kind.");
        g.notes.push_back("Enables the GKrellM scale profile where no explicit profile is set.");
    } else {
        g.summary = "No fixed chart grid counts found.";
    }
    p.groups.push_back(std::move(g));
}

void addIntervalGroup(SettingsImportPreview &p) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::Intervals;
    g.name = "Per-panel intervals";
    g.available = p.panelIntervalSeconds.has_value();
    g.defaultChecked = g.available;
    g.lossy = false;
    if (g.available) {
        std::ostringstream ss;
        ss << "default interval=" << *p.panelIntervalSeconds << "s";
        g.summary = ss.str();
        g.notes.push_back("Applied to existing panel intervals (light refresh where possible).");
    } else {
        g.summary = "No interval settings found.";
    }
    p.groups.push_back(std::move(g));
}

void addThresholdGroup(SettingsImportPreview &p, const std::vector<std::string> &notes = {}) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::Thresholds;
    g.name = "Thresholds / alerts";
    g.available = p.hasThresholds;
    g.defaultChecked = false; // opt-in, even when values were found
    g.lossy = false;
    if (g.available) {
        std::ostringstream ss;
        ss << p.thresholds.size() << " threshold group(s): ";
        for (std::size_t i = 0; i < p.thresholds.size(); ++i) {
            if (i) ss << ", ";
            const auto &t = p.thresholds[i];
            ss << t.kind << " (";
            bool first = true;
            const auto add = [&](const char *label, double value) {
                if (value <= 0.0) return;
                if (!first) ss << ' ';
                ss << label << '=' << value;
                first = false;
            };
            add("warnHigh", t.warnAbove);
            add("alarmHigh", t.alarmAbove);
            add("warnLow", t.warnBelow);
            add("alarmLow", t.alarmBelow);
            ss << ')';
        }
        g.summary = ss.str();
        g.notes.push_back("Applied to the first matching panel; sensor limits cover every sensor row.");
        g.notes.insert(g.notes.end(), notes.begin(), notes.end());
    } else {
        g.summary = "No threshold settings found.";
    }
    p.groups.push_back(std::move(g));
}

bool hasLimit(const ImportedThreshold &t) {
    return t.warnAbove > 0.0 || t.alarmAbove > 0.0 || t.warnBelow > 0.0 || t.alarmBelow > 0.0;
}

std::optional<std::string> readLineValue(const std::string &line, const std::string &key) {
    if (line.rfind(key, 0) != 0) return std::nullopt;
    // require word boundary
    if (line.size() > key.size()) {
        const char next = line[key.size()];
        if (std::isalnum(static_cast<unsigned char>(next)) || next == '_') return std::nullopt;
    }
    std::string rest = trim(line.substr(key.size()));
    if (!rest.empty() && rest[0] == '=') rest = trim(rest.substr(1));
    if (rest.empty()) return std::nullopt;
    return rest;
}

/// Parse `cpu chart_config [name] h res fixed_grids auto stick sequence ...`.
/// The first six integers are GKrellM's chartconfig header; `chart_data` groups
/// after `:` are deliberately ignored here.
std::optional<ImportedChartGrid> parseChartConfigLine(const std::string &line,
                                                     std::vector<std::string> &skipped) {
    constexpr std::string_view keyword("chart_config");
    const std::size_t pos = line.find(keyword);
    if (pos == std::string::npos) return std::nullopt;
    if (pos > 0 && !std::isspace(static_cast<unsigned char>(line[pos - 1]))) return std::nullopt;
    const std::size_t after = pos + keyword.size();
    if (after < line.size() && !std::isspace(static_cast<unsigned char>(line[after])))
        return std::nullopt;

    const std::string prefix = trim(line.substr(0, pos));
    if (prefix.empty()) return std::nullopt;
    std::string rest = trim(line.substr(after));
    const auto colon = rest.find(':');
    if (colon != std::string::npos) rest = trim(rest.substr(0, colon));

    std::istringstream ls(rest);
    std::vector<int> values;
    std::string token;
    while (values.size() < 6 && ls >> token) {
        if (auto n = parseInt(token)) values.push_back(*n);
    }
    if (values.size() < 6) return std::nullopt;
    const int fixedGrids = values[2];
    if (fixedGrids <= 0 || fixedGrids > 5) return std::nullopt;

    const auto kind = mapGkrellmMonitor(prefix, skipped);
    if (!kind || !isKnownPanelKind(*kind)) return std::nullopt;
    return ImportedChartGrid{*kind, fixedGrids};
}

/// GKrellM writes `alert_config` (older configs: `alertconfig`) after the
/// monitor name and keyword: `cpu alert_config limits ...`. Return the monitor
/// prefix and the alert command with its arguments.
std::optional<std::pair<std::string, std::string>> splitAlertLine(const std::string &line) {
    static const char *keywords[] = {"alert_config", "alertconfig"};
    for (const char *keyword : keywords) {
        const std::string kw(keyword);
        const std::size_t pos = line.find(kw);
        if (pos == std::string::npos) continue;
        if (pos > 0 && !std::isspace(static_cast<unsigned char>(line[pos - 1]))) continue;
        const std::size_t after = pos + kw.size();
        if (after < line.size() && !std::isspace(static_cast<unsigned char>(line[after])))
            continue;
        const std::string prefix = trim(line.substr(0, pos));
        const std::string args = trim(line.substr(after));
        if (prefix.empty() || args.empty()) return std::nullopt;
        return std::make_pair(prefix, args);
    }
    return std::nullopt;
}

std::optional<std::array<double, 4>> parseFourDoubles(const std::string &text) {
    std::istringstream in(text);
    std::array<double, 4> out{};
    for (double &value : out)
        if (!(in >> value)) return std::nullopt;
    return out;
}

struct GkAlert {
    std::array<double, 4> limits{}; // alarmHigh, warnHigh, warnLow, alarmLow (unscaled)
    bool checkHigh = true;
    bool checkLow = true;
    bool seenLimits = false;
};

/// Only monitors with a xerotop equivalent are mapped. Swap has no threshold
/// panel here, so its config is reported instead of being applied to memory.
std::optional<std::string> gkThresholdKind(const std::string &prefix, bool &swap) {
    std::string n = lower(prefix);
    for (char &c : n)
        if (c == '"' || c == '\'') c = ' ';
    n = trim(n);
    if (n == "cpu" || n.rfind("cpu ", 0) == 0) return "cpu";
    if (n.rfind("meminfo mem", 0) == 0) return "memory";
    if (n.rfind("meminfo swap", 0) == 0) {
        swap = true;
        return std::nullopt;
    }
    if (n.rfind("sensor ", 0) == 0 || n.rfind("sensors ", 0) == 0) return "sensors";
    if (n.rfind("net ", 0) == 0) return "net";
    return std::nullopt;
}

} // namespace

SettingsImportPreview parseKrellixSettings(const std::string &path) {
    SettingsImportPreview p;
    p.backend = "krellix";
    p.source = path;
    std::string err;
    const std::string text = readFile(path, err);
    if (!err.empty()) { p.error = err; return p; }
    const auto ini = parseIni(text);

    if (auto it = ini.find("monitors"); it != ini.end()) {
        auto orderIt = it->second.find("order");
        if (orderIt != it->second.end()) {
            std::string order = orderIt->second;
            for (char &c : order) if (c == ',' || c == ';') c = ' ';
            std::istringstream ss(order);
            std::string id;
            while (ss >> id) {
                id = lower(trim(id));
                if (id.empty()) continue;
                std::string section = "monitor." + id;
                auto secIt = ini.find(section);
                if (secIt == ini.end()) secIt = ini.find(id);
                if (secIt != ini.end()) {
                    auto en = secIt->second.find("enabled");
                    if (en != secIt->second.end() && !parseBool(en->second, true)) {
                        p.skipped.push_back(id + " (disabled)");
                        continue;
                    }
                }
                if (auto mapped = mapKrellixMonitor(id, p.skipped)) {
                    if (isKnownPanelKind(*mapped))
                        p.panelKinds.push_back(*mapped);
                    else
                        p.skipped.push_back(id + " (unknown kind " + *mapped + ")");
                }
            }
        }
    }
    if (p.panelKinds.empty()) {
        for (const auto &[section, kv] : ini) {
            if (section.rfind("monitor.", 0) != 0) continue;
            const std::string id = section.substr(std::string("monitor.").size());
            auto en = kv.find("enabled");
            if (en != kv.end() && !parseBool(en->second, true)) continue;
            if (auto mapped = mapKrellixMonitor(id, p.skipped)) {
                if (isKnownPanelKind(*mapped)) p.panelKinds.push_back(*mapped);
            }
        }
    }

    if (auto it = ini.find("window"); it != ini.end()) {
        if (auto v = it->second.find("pos_x"); v != it->second.end()) if (auto n = parseInt(v->second)) { p.x = *n; p.floating = true; }
        if (auto v = it->second.find("x"); v != it->second.end()) if (auto n = parseInt(v->second)) { p.x = *n; p.floating = true; }
        if (auto v = it->second.find("pos_y"); v != it->second.end()) if (auto n = parseInt(v->second)) { p.y = *n; p.floating = true; }
        if (auto v = it->second.find("y"); v != it->second.end()) if (auto n = parseInt(v->second)) { p.y = *n; p.floating = true; }
    }
    if (auto it = ini.find("appearance"); it != ini.end()) {
        if (auto v = it->second.find("panel_width"); v != it->second.end()) if (auto n = parseInt(v->second)) p.thickness = std::max(20, *n);
        if (auto v = it->second.find("width"); v != it->second.end()) if (!p.thickness) if (auto n = parseInt(v->second)) p.thickness = std::max(20, *n);
    }
    if (auto it = ini.find("update"); it != ini.end()) {
        if (auto v = it->second.find("interval_ms"); v != it->second.end()) {
            if (auto n = parseDouble(v->second)) p.panelIntervalSeconds = std::max(0.1, *n / 1000.0);
        }
    }

    // Krellix stores only CPU and temperature upper limits. Values come from
    // QSettings keys `monitors/cpu/warn_percent` etc.; QSettings INI writes the
    // section with a slash, which parseIni() lowercases along with the keys.
    std::vector<std::string> thresholdNotes;
    const auto addKrellixThresholds = [&](const char *section, const char *kind,
                                          const char *warnKey, const char *alarmKey) {
        auto it = ini.find(section);
        if (it == ini.end()) return;
        ImportedThreshold t;
        t.kind = kind;
        for (const auto &[key, value] : it->second) {
            if (key == warnKey) {
                if (auto n = parseDouble(value)) t.warnAbove = std::max(0.0, *n);
            } else if (key == alarmKey) {
                if (auto n = parseDouble(value)) t.alarmAbove = std::max(0.0, *n);
            }
        }
        if (hasLimit(t))
            p.thresholds.push_back(std::move(t));
    };
    addKrellixThresholds("monitors/cpu", "cpu", "warn_percent", "critical_percent");
    addKrellixThresholds("monitors/sensors", "sensors", "warn_celsius", "crit_celsius");
    if (!p.thresholds.empty())
        thresholdNotes.push_back("Only upper limits are stored by krellix; low limits stay unset.");
    p.hasThresholds = !p.thresholds.empty();

    addPanelGroup(p);
    addPlacementGroup(p);
    addIntervalGroup(p);
    addThresholdGroup(p, thresholdNotes);
    p.ok = true;
    return p;
}

SettingsImportPreview parseGkrellmUserConfig(const std::string &path) {
    SettingsImportPreview p;
    p.backend = "gkrellm";
    p.source = path;
    std::string err;
    const std::string text = readFile(path, err);
    if (!err.empty()) { p.error = err; return p; }

    double factor = 1000.0;       // GKRELLM_FLOAT_FACTOR default
    double sensorFactor = 1000.0; // overridden by `gkrellm_float_factor` when present
    std::unordered_map<std::string, GkAlert> alerts;
    std::vector<std::string> alertOrder;

    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string t = trim(line);
        if (t.empty() || t[0] == '#') continue;

        {
            std::istringstream ls(t);
            std::string a, b, c;
            ls >> a >> b >> c;
            if (lower(b) == "enable" && !c.empty()) {
                if (parseBool(c, false)) {
                    if (auto mapped = mapGkrellmMonitor(a, p.skipped)) {
                        if (isKnownPanelKind(*mapped)) p.panelKinds.push_back(*mapped);
                    }
                } else {
                    p.skipped.push_back(a + " (disabled)");
                }
                continue;
            }
            if (a.rfind("enable_", 0) == 0 && !b.empty()) {
                const std::string name = a.substr(std::string("enable_").size());
                if (parseBool(b, false)) {
                    if (auto mapped = mapGkrellmMonitor(name, p.skipped)) {
                        if (isKnownPanelKind(*mapped)) p.panelKinds.push_back(*mapped);
                    }
                }
                continue;
            }
        }

        if (auto v = readLineValue(t, "gkrellm_update_HZ")) {
            if (auto n = parseDouble(*v)) { if (*n > 0) p.panelIntervalSeconds = std::max(0.1, 1.0 / *n); }
            continue;
        }
        if (auto v = readLineValue(t, "update_HZ")) {
            if (auto n = parseDouble(*v)) { if (*n > 0) p.panelIntervalSeconds = std::max(0.1, 1.0 / *n); }
            continue;
        }
        if (auto v = readLineValue(t, "chart_width")) {
            if (auto n = parseInt(*v)) p.thickness = std::max(20, *n);
            continue;
        }
        if (auto v = readLineValue(t, "gkrellm_x_position")) {
            if (auto n = parseInt(*v)) { p.x = *n; p.floating = true; }
            continue;
        }
        if (auto v = readLineValue(t, "gkrellm_y_position")) {
            if (auto n = parseInt(*v)) { p.y = *n; p.floating = true; }
            continue;
        }
        if (auto v = readLineValue(t, "float_factor")) {
            if (auto n = parseDouble(*v); n && *n > 0.0)
                factor = *n;
            continue;
        }
        if (auto v = readLineValue(t, "gkrellm_float_factor")) {
            if (auto n = parseDouble(*v); n && *n > 0.0)
                sensorFactor = *n;
            continue;
        }
        if (auto grid = parseChartConfigLine(t, p.skipped)) {
            bool seen = false;
            for (const auto &existing : p.chartGrids)
                if (existing.kind == grid->kind) seen = true;
            if (!seen) p.chartGrids.push_back(*grid);
            continue;
        }
        if (auto alert = splitAlertLine(t)) {
            std::istringstream ls(alert->second);
            std::string command, args;
            ls >> command;
            std::getline(ls, args);
            args = trim(args);
            if (command == "limits") {
                if (auto limits = parseFourDoubles(args)) {
                    GkAlert &a = alerts[alert->first];
                    if (alertOrder.end() ==
                        std::find(alertOrder.begin(), alertOrder.end(), alert->first))
                        alertOrder.push_back(alert->first);
                    a.limits = *limits;
                    a.seenLimits = true;
                }
            } else if (command == "values") {
                std::istringstream vs(args);
                int updates = 0, high = 0, low = 0, hardwired = 0;
                if (vs >> updates >> high >> low >> hardwired) {
                    GkAlert &a = alerts[alert->first];
                    if (alertOrder.end() ==
                        std::find(alertOrder.begin(), alertOrder.end(), alert->first))
                        alertOrder.push_back(alert->first);
                    a.checkHigh = high != 0;
                    a.checkLow = low != 0;
                }
            }
        }
    }

    std::vector<std::string> thresholdNotes;
    std::vector<std::string> seenKinds;
    for (const auto &prefix : alertOrder) {
        const GkAlert &a = alerts.at(prefix);
        if (!a.seenLimits) continue;
        bool swap = false;
        const auto kind = gkThresholdKind(prefix, swap);
        if (!kind) {
            if (swap)
                thresholdNotes.push_back("meminfo swap limits are not imported (no swap panel).");
            else
                thresholdNotes.push_back(prefix + " limits have no xerotop panel.");
            continue;
        }
        if (std::find(seenKinds.begin(), seenKinds.end(), *kind) != seenKinds.end()) {
            thresholdNotes.push_back(prefix + " limits were skipped; " + *kind +
                                     " already has imported limits.");
            continue;
        }

        const double scale = *kind == "sensors" ? sensorFactor : factor;
        ImportedThreshold t;
        t.kind = *kind;
        if (a.checkHigh) {
            t.alarmAbove = std::max(0.0, a.limits[0] / scale);
            t.warnAbove = std::max(0.0, a.limits[1] / scale);
        }
        if (a.checkLow) {
            t.warnBelow = std::max(0.0, a.limits[2] / scale);
            t.alarmBelow = std::max(0.0, a.limits[3] / scale);
        }
        if (hasLimit(t)) {
            seenKinds.push_back(*kind);
            p.thresholds.push_back(std::move(t));
        }
    }
    p.hasThresholds = !p.thresholds.empty();

    std::vector<std::string> uniq;
    for (const auto &k : p.panelKinds) {
        if (std::find(uniq.begin(), uniq.end(), k) == uniq.end()) uniq.push_back(k);
    }
    p.panelKinds = std::move(uniq);

    addPanelGroup(p);
    addPlacementGroup(p);
    addIntervalGroup(p);
    addThresholdGroup(p, thresholdNotes);
    addChartGridGroup(p);
    p.ok = true;
    return p;
}

SettingsApplyResult applySettingsImport(Document &doc, const SettingsImportPreview &preview,
                                        bool applyPanelList, bool applyPlacement,
                                        bool applyIntervals, bool applyThresholds, bool applyChartGrids) {
    SettingsApplyResult r;
    if (!preview.ok) {
        r.error = preview.error.empty() ? "invalid import preview" : preview.error;
        return r;
    }

    if (applyPlacement) {
        if (preview.thickness) {
            doc.setInt("bar.thickness", *preview.thickness);
            r.applied.push_back("bar.thickness");
        }
        if (preview.floating.has_value()) {
            doc.setBool("bar.floating", *preview.floating);
            r.applied.push_back("bar.floating");
        }
        if (preview.x) { doc.setInt("bar.x", *preview.x); r.applied.push_back("bar.x"); }
        if (preview.y) { doc.setInt("bar.y", *preview.y); r.applied.push_back("bar.y"); }
        if (!preview.thickness && !preview.floating && !preview.x && !preview.y)
            r.skipped.push_back("placement (nothing to apply)");
    }

    if (applyIntervals) {
        if (preview.panelIntervalSeconds) {
            toml::array *panels = doc.panelArray();
            if (panels) {
                for (auto &node : *panels) {
                    if (auto *t = node.as_table())
                        t->insert_or_assign("interval", *preview.panelIntervalSeconds);
                }
                r.applied.push_back("panel intervals");
            } else {
                r.skipped.push_back("intervals (no panels in config)");
            }
        } else {
            r.skipped.push_back("intervals (nothing to apply)");
        }
    }

    if (applyPanelList) {
        if (preview.panelKinds.empty()) {
            r.skipped.push_back("panel list (nothing to apply)");
        } else {
            toml::array panels;
            for (const auto &kind : preview.panelKinds) {
                toml::table t;
                t.insert("type", kind);
                panels.push_back(std::move(t));
            }
            doc.table().insert_or_assign("panel", std::move(panels));
            r.applied.push_back("panel list/order (panel block comments may be lost)");
        }
    }

    if (applyThresholds) {
        if (preview.thresholds.empty()) {
            r.skipped.push_back("thresholds (nothing to apply)");
        } else {
            toml::array *panels = doc.panelArray();
            const auto writeLimit = [&](std::size_t index, const char *key, double value) {
                const std::string path = "panel." + std::to_string(index) + "." + key;
                if (value > 0.0)
                    doc.setDouble(path, value);
                else
                    doc.erase(path);
            };
            for (const auto &t : preview.thresholds) {
                std::optional<std::size_t> target;
                if (panels) {
                    for (std::size_t i = 0; i < panels->size(); ++i) {
                        const auto *panel = (*panels)[i].as_table();
                        if (!panel) continue;
                        const auto *type = panel->get("type");
                        if (type && type->is_string() && type->as_string()->get() == t.kind) {
                            target = i;
                            break;
                        }
                    }
                }
                if (!target) {
                    r.skipped.push_back("thresholds for " + t.kind + " (no matching panel)");
                    continue;
                }
                writeLimit(*target, "warn_above", t.warnAbove);
                writeLimit(*target, "alarm_above", t.alarmAbove);
                writeLimit(*target, "warn_below", t.warnBelow);
                writeLimit(*target, "alarm_below", t.alarmBelow);
                r.applied.push_back("thresholds for " + t.kind);
            }
        }
    }

    if (applyChartGrids) {
        if (preview.chartGrids.empty()) {
            r.skipped.push_back("chart grids (nothing to apply)");
        } else {
            toml::array *panels = doc.panelArray();
            for (const auto &grid : preview.chartGrids) {
                std::optional<std::size_t> target;
                if (panels) {
                    for (std::size_t i = 0; i < panels->size(); ++i) {
                        const auto *panel = (*panels)[i].as_table();
                        if (!panel) continue;
                        const auto *type = panel->get("type");
                        if (type && type->is_string() && type->as_string()->get() == grid.kind) {
                            target = i;
                            break;
                        }
                    }
                }
                if (!target) {
                    r.skipped.push_back("chart grids for " + grid.kind + " (no matching panel)");
                    continue;
                }
                const std::string base = "panel." + std::to_string(*target) + ".";
                doc.setInt(base + "graph_fixed_grids", grid.fixedGrids);
                if (!(*panels)[*target].as_table()->get("graph_scale"))
                    doc.setString(base + "graph_scale", "gkrellm");
                r.applied.push_back("chart grids for " + grid.kind);
            }
        }
    }

    r.ok = true;
    return r;
}

} // namespace xerotop
