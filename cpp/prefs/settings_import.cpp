#include "settings_import.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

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

void addThresholdGroup(SettingsImportPreview &p) {
    SettingsImportGroup g;
    g.kind = SettingsImportGroupKind::Thresholds;
    g.name = "Thresholds / alerts";
    g.available = p.hasThresholds;
    g.defaultChecked = false;
    g.lossy = false;
    g.summary = g.available ? "Threshold values were found."
                           : "No threshold settings found.";
    if (g.available)
        g.notes.push_back("Threshold runtime is not implemented yet; import is disabled.");
    p.groups.push_back(std::move(g));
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

    for (const auto &[section, kv] : ini) {
        (void)section;
        for (const auto &[k, _] : kv) {
            if (k.find("warn") != std::string::npos || k.find("crit") != std::string::npos ||
                k.find("alarm") != std::string::npos) {
                p.hasThresholds = true;
                break;
            }
        }
        if (p.hasThresholds) break;
    }

    addPanelGroup(p);
    addPlacementGroup(p);
    addIntervalGroup(p);
    addThresholdGroup(p);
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
        if (t.find("alertconfig") != std::string::npos || t.find("alert_") != std::string::npos) {
            p.hasThresholds = true;
        }
    }

    std::vector<std::string> uniq;
    for (const auto &k : p.panelKinds) {
        if (std::find(uniq.begin(), uniq.end(), k) == uniq.end()) uniq.push_back(k);
    }
    p.panelKinds = std::move(uniq);

    addPanelGroup(p);
    addPlacementGroup(p);
    addIntervalGroup(p);
    addThresholdGroup(p);
    p.ok = true;
    return p;
}

SettingsApplyResult applySettingsImport(Document &doc, const SettingsImportPreview &preview,
                                        bool applyPanelList, bool applyPlacement,
                                        bool applyIntervals, bool applyThresholds) {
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

    if (applyThresholds)
        r.skipped.push_back("thresholds (alert runtime not implemented yet)");

    r.ok = true;
    return r;
}

} // namespace xerotop
