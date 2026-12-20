#include "config.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>

#include "merge.h"
#include "toml_util.h"

namespace xerotop {
namespace {

using toml_util::Reader;

std::string joinErrors(const Diagnostics &diagnostics) {
    std::string out;
    for (const std::string &error : diagnostics.errors) {
        if (!out.empty())
            out.append("; ");
        out.append(error);
    }
    return out;
}

const toml::table *section(const toml::table &root, std::string_view key, Diagnostics *diagnostics,
                           bool strict) {
    const toml::node *node = root.get(key);
    if (!node)
        return nullptr;
    if (const toml::table *table = node->as_table())
        return table;
    if (strict && diagnostics)
        diagnostics->add(std::string(key) + ": expected a table");
    return nullptr;
}

const toml::array *array(const toml::table &root, std::string_view key, Diagnostics *diagnostics,
                         bool strict) {
    const toml::node *node = root.get(key);
    if (!node)
        return nullptr;
    if (const toml::array *items = node->as_array())
        return items;
    if (strict && diagnostics)
        diagnostics->add(std::string(key) + ": expected an array");
    return nullptr;
}

std::filesystem::path configHome() {
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME"); xdg && *xdg)
        return std::filesystem::path(xdg);
    const char *home = std::getenv("HOME");
    return std::filesystem::path(home ? home : "") / ".config";
}

BarConfig parseBar(const toml::table &table, Diagnostics *diagnostics, bool strict) {
    BarConfig bar;
    Reader r(table, diagnostics, "bar", strict);
    bar.edge = r.enumeration("edge", bar.edge, edgeFromToml);
    bar.thickness = r.intValue("thickness", bar.thickness);
    bar.length = r.barLength("length", bar.length);
    bar.align = r.enumeration("align", bar.align, alignFromToml);
    bar.layer = r.enumeration("layer", bar.layer, layerFromToml);
    bar.monitor = r.monitor("monitor", bar.monitor);
    bar.smooth = r.boolean("smooth", bar.smooth);
    bar.smoothBattery = r.boolean("smooth_battery", bar.smoothBattery);
    bar.meterThickness = r.intValue("meter_thickness", bar.meterThickness);
    bar.graphGamma = r.number("graph_gamma", bar.graphGamma);
    bar.opacity = r.number("opacity", bar.opacity);
    bar.reverse = r.boolean("reverse", bar.reverse);
    bar.cornerRadius = r.intValue("corner_radius", bar.cornerRadius);
    bar.cornerMode = r.enumeration("corner_mode", bar.cornerMode, cornerModeFromToml);
    bar.floating = r.boolean("floating", bar.floating);
    bar.x = r.intValue("x", bar.x);
    bar.y = r.intValue("y", bar.y);
    bar.followThemeCharts = r.optionalBool("follow_theme_charts");
    (void)strict;
    return bar;
}

PanelConfig parsePanelFields(const toml::table &table, std::string_view prefix,
                             Diagnostics *diagnostics, bool strict) {
    PanelConfig panel;
    Reader r(table, diagnostics, std::string(prefix), strict);
    panel.kind = r.string("type", panel.kind);
    panel.interval = r.number("interval", panel.interval);
    panel.barInterval = r.optionalNumber("bar_interval");
    panel.barEmaPeriod = r.optionalInt("bar_ema_period");
    panel.graphScale = r.optionalEnumeration<ScaleProfile>("graph_scale", scaleProfileFromToml);
    panel.graphScaleMax = r.optionalNumber("graph_scale_max");
    panel.graphFixedGrids = r.optionalInt("graph_fixed_grids");
    if (panel.graphFixedGrids && (*panel.graphFixedGrids < 0 || *panel.graphFixedGrids > 5)) {
        if (strict && diagnostics)
            diagnostics->add(std::string(prefix) + ": graph_fixed_grids must be 0..5");
        panel.graphFixedGrids.reset();
    }
    panel.cpuStack = r.optionalBool("cpu_stack");
    panel.omitNice = r.optionalBool("omit_nice");
    panel.textFormat = r.optionalString("text_format");
    panel.warnAbove = r.optionalNumber("warn_above");
    panel.alarmAbove = r.optionalNumber("alarm_above");
    panel.warnBelow = r.optionalNumber("warn_below");
    panel.alarmBelow = r.optionalNumber("alarm_below");
    panel.graph = r.boolean("graph", panel.graph);
    panel.showCapacity = r.boolean("show_capacity", panel.showCapacity);
    panel.showDiskTotal = r.boolean("show_disk_total", panel.showDiskTotal);
    panel.core = r.intValue("core", panel.core);
    panel.showHostname = r.boolean("show_hostname", panel.showHostname);
    panel.shortHostname = r.boolean("short_hostname", panel.shortHostname);
    panel.showKernel = r.boolean("show_kernel", panel.showKernel);
    panel.hostAboveClock = r.boolean("host_above_clock", panel.hostAboveClock);
    panel.hostnameFont = r.enumeration("hostname_font", panel.hostnameFont, fontSizeFromToml);
    panel.kernelFont = r.enumeration("kernel_font", panel.kernelFont, fontSizeFromToml);
    panel.kernelFormat =
        r.enumeration("kernel_format", panel.kernelFormat, kernelFormatFromToml);
    panel.hostnameColor = r.enumeration("hostname_color", panel.hostnameColor, textColorFromToml);
    panel.kernelColor = r.enumeration("kernel_color", panel.kernelColor, textColorFromToml);
    panel.showLabel = r.boolean("show_label", panel.showLabel);
    panel.overlayText = r.optionalBool("overlay_text");
    panel.overlayTextCorner =
        r.optionalEnumeration<OverlayTextCorner>("overlay_text_corner", overlayTextCornerFromToml);
    panel.netLeds = r.optionalEnumeration<NetLedMode>("net_leds", netLedModeFromToml);
    panel.showIcon = r.optionalBool("show_icon");
    panel.showBar = r.optionalBool("show_bar");
    panel.graphHeight = r.optionalInt("graph_height");
    panel.graphWindow = r.optionalNumber("graph_window");
    panel.graphWidth = r.optionalInt("graph_width");
    panel.count = r.optionalSize("count");
    panel.showLoad = r.boolean("show_load", panel.showLoad);
    panel.scrollStep = r.optionalNumber("scroll_step");
    panel.timeFormat = r.optionalString("time_format");
    panel.dateFormat = r.optionalString("date_format");
    panel.humanReadable = r.optionalBool("human_readable");
    panel.iconsOnly = r.boolean("icons_only", panel.iconsOnly);
    panel.columns = r.optionalInt("columns");
    panel.iconSize = r.optionalInt("icon_size");
    (void)strict;
    return panel;
}

void parseTemp(const toml::table &root, Config &config, Diagnostics *diagnostics, bool strict) {
    if (const toml::table *table =
            section(root, "temp", diagnostics, strict)) {
        const toml::array *items = array(*table, "sensor", diagnostics, strict);
        if (items) {
            std::vector<TempSensor> sensors;
            bool lost = false;
            std::size_t index = 0;
            for (const toml::node &item : *items) {
                const toml::table *entry = item.as_table();
                if (!entry) {
                    lost = true;
                    if (strict && diagnostics)
                        diagnostics->add("temp.sensor[" + std::to_string(index) +
                                         "]: expected a table");
                    ++index;
                    continue;
                }
                const std::string prefix = "temp.sensor[" + std::to_string(index) + "]";
                if (auto sensor = parseTempSensor(*entry, prefix, diagnostics, strict))
                    sensors.push_back(std::move(*sensor));
                else
                    lost = true;
                ++index;
            }
            // Rust's lenient `lenient(&x, &[])` treats `sensor` as one value: if
            // any row is invalid the whole list falls back to the (empty)
            // default rather than keeping a partial list.
            if (strict || !lost)
                config.temp.sensors = std::move(sensors);
        }
    }
}

void parseHeader(const toml::table &root, Config &config, Diagnostics *diagnostics, bool strict) {
    const toml::array *items = array(root, "header_button", diagnostics, strict);
    if (!items)
        return;
    std::vector<HeaderButton> buttons;
    std::size_t index = 0;
    for (const toml::node &item : *items) {
        const toml::table *entry = item.as_table();
        if (!entry) {
            if (strict && diagnostics)
                diagnostics->add("header_button[" + std::to_string(index) +
                                 "]: expected a table");
            ++index;
            continue;
        }
        const std::string prefix = "header_button[" + std::to_string(index) + "]";
        if (auto button = parseHeaderButton(*entry, prefix, diagnostics, strict))
            buttons.push_back(std::move(*button));
        ++index;
    }
    config.header = std::move(buttons);
}

void parsePanels(const toml::table &root, Config &config, Diagnostics *diagnostics, bool strict) {
    const toml::array *items = array(root, "panel", diagnostics, strict);
    if (!items)
        return;
    std::vector<PanelConfig> panels;
    bool lost = false;
    std::size_t index = 0;
    for (const toml::node &item : *items) {
        const toml::table *entry = item.as_table();
        if (!entry) {
            lost = true;
            if (strict && diagnostics)
                diagnostics->add("panel[" + std::to_string(index) + "]: expected a table");
            ++index;
            continue;
        }
        const std::string prefix = "panel[" + std::to_string(index) + "]";
        if (auto panel = parsePanel(*entry, prefix, diagnostics, strict))
            panels.push_back(std::move(*panel));
        else
            lost = true;
        ++index;
    }
    if (strict || !lost)
        config.panel = std::move(panels);
    // Lenient salvage: an entirely unrecoverable list keeps the defaults, just
    // like the Rust `!kept.is_empty()` guard.
}

} // namespace

// ---- enum <-> TOML strings ------------------------------------------------

std::string_view tomlName(Edge value) {
    switch (value) {
    case Edge::Left: return "left";
    case Edge::Right: return "right";
    case Edge::Top: return "top";
    case Edge::Bottom: return "bottom";
    }
    return "right";
}

std::string_view tomlName(KernelFormat value) {
    switch (value) {
    case KernelFormat::OsFull: return "os-full";
    case KernelFormat::OsShort: return "os-short";
    case KernelFormat::OsOnly: return "os-only";
    case KernelFormat::Full: return "full";
    case KernelFormat::Short: return "short";
    }
    return "os-full";
}

std::string_view tomlName(TextColor value) {
    switch (value) {
    case TextColor::Muted: return "muted";
    case TextColor::Label: return "label";
    case TextColor::Value: return "value";
    }
    return "muted";
}

std::string_view tomlName(FontSize value) {
    switch (value) {
    case FontSize::Small: return "small";
    case FontSize::Medium: return "medium";
    case FontSize::Large: return "large";
    }
    return "small";
}

std::string_view tomlName(CornerMode value) {
    switch (value) {
    case CornerMode::Uniform: return "uniform";
    case CornerMode::OppositeEdges: return "oppositeedges";
    case CornerMode::EdgeAware: return "edgeaware";
    }
    return "uniform";
}

std::string_view tomlName(OverlayTextCorner value) {
    switch (value) {
    case OverlayTextCorner::Auto: return "auto";
    case OverlayTextCorner::TopLeft: return "top-left";
    case OverlayTextCorner::TopCenter: return "top-center";
    case OverlayTextCorner::TopRight: return "top-right";
    case OverlayTextCorner::BottomLeft: return "bottom-left";
    case OverlayTextCorner::BottomCenter: return "bottom-center";
    case OverlayTextCorner::BottomRight: return "bottom-right";
    }
    return "auto";
}

std::string_view tomlName(NetLedMode value) {
    switch (value) {
    case NetLedMode::Auto: return "auto";
    case NetLedMode::Off: return "off";
    case NetLedMode::Dots: return "dots";
    case NetLedMode::Rect: return "rect";
    }
    return "auto";
}

std::string_view tomlName(Align value) {
    switch (value) {
    case Align::Start: return "start";
    case Align::Center: return "center";
    case Align::End: return "end";
    }
    return "center";
}

std::string_view tomlName(Layer value) {
    switch (value) {
    case Layer::Background: return "background";
    case Layer::Bottom: return "bottom";
    case Layer::Top: return "top";
    case Layer::Overlay: return "overlay";
    }
    return "top";
}

std::string_view tomlName(HeaderSlot value) {
    switch (value) {
    case HeaderSlot::TimeLeft: return "time-left";
    case HeaderSlot::TimeRight: return "time-right";
    case HeaderSlot::DateLeft: return "date-left";
    case HeaderSlot::DateRight: return "date-right";
    }
    return "time-left";
}

std::string_view tomlName(ScaleProfile value) {
    switch (value) {
    case ScaleProfile::Current: return "current";
    case ScaleProfile::Gkrellm: return "gkrellm";
    case ScaleProfile::Krellix: return "krellix";
    }
    return "current";
}

std::optional<Edge> edgeFromToml(std::string_view text) {
    if (text == "left") return Edge::Left;
    if (text == "right") return Edge::Right;
    if (text == "top") return Edge::Top;
    if (text == "bottom") return Edge::Bottom;
    return std::nullopt;
}

std::optional<KernelFormat> kernelFormatFromToml(std::string_view text) {
    if (text == "os-full") return KernelFormat::OsFull;
    if (text == "os-short") return KernelFormat::OsShort;
    if (text == "os-only") return KernelFormat::OsOnly;
    if (text == "full") return KernelFormat::Full;
    if (text == "short") return KernelFormat::Short;
    return std::nullopt;
}

std::optional<TextColor> textColorFromToml(std::string_view text) {
    if (text == "muted") return TextColor::Muted;
    if (text == "label") return TextColor::Label;
    if (text == "value") return TextColor::Value;
    return std::nullopt;
}

std::optional<FontSize> fontSizeFromToml(std::string_view text) {
    if (text == "small") return FontSize::Small;
    if (text == "medium") return FontSize::Medium;
    if (text == "large") return FontSize::Large;
    return std::nullopt;
}

std::optional<CornerMode> cornerModeFromToml(std::string_view text) {
    if (text == "uniform") return CornerMode::Uniform;
    if (text == "oppositeedges") return CornerMode::OppositeEdges;
    if (text == "edgeaware") return CornerMode::EdgeAware;
    return std::nullopt;
}

std::optional<OverlayTextCorner> overlayTextCornerFromToml(std::string_view text) {
    if (text == "auto") return OverlayTextCorner::Auto;
    if (text == "top-left") return OverlayTextCorner::TopLeft;
    if (text == "top-center") return OverlayTextCorner::TopCenter;
    if (text == "top-right") return OverlayTextCorner::TopRight;
    if (text == "bottom-left") return OverlayTextCorner::BottomLeft;
    if (text == "bottom-center") return OverlayTextCorner::BottomCenter;
    if (text == "bottom-right") return OverlayTextCorner::BottomRight;
    return std::nullopt;
}

std::optional<NetLedMode> netLedModeFromToml(std::string_view text) {
    if (text == "auto") return NetLedMode::Auto;
    if (text == "off") return NetLedMode::Off;
    if (text == "dots" || text == "painted") return NetLedMode::Dots;
    if (text == "rect") return NetLedMode::Rect;
    return std::nullopt;
}

std::optional<Align> alignFromToml(std::string_view text) {
    if (text == "start") return Align::Start;
    if (text == "center") return Align::Center;
    if (text == "end") return Align::End;
    return std::nullopt;
}

std::optional<Layer> layerFromToml(std::string_view text) {
    if (text == "background") return Layer::Background;
    if (text == "bottom") return Layer::Bottom;
    if (text == "top") return Layer::Top;
    if (text == "overlay") return Layer::Overlay;
    return std::nullopt;
}

std::optional<HeaderSlot> headerSlotFromToml(std::string_view text) {
    if (text == "time-left") return HeaderSlot::TimeLeft;
    if (text == "time-right") return HeaderSlot::TimeRight;
    if (text == "date-left") return HeaderSlot::DateLeft;
    if (text == "date-right") return HeaderSlot::DateRight;
    return std::nullopt;
}

std::optional<ScaleProfile> scaleProfileFromToml(std::string_view text) {
    if (text == "current") return ScaleProfile::Current;
    if (text == "gkrellm") return ScaleProfile::Gkrellm;
    if (text == "krellix") return ScaleProfile::Krellix;
    return std::nullopt;
}

// ---- defaults -------------------------------------------------------------

PanelConfig defaultPanelConfig() { return PanelConfig{}; }

std::vector<PanelConfig> defaultPanels() {
    static constexpr const char *kinds[] = {"header",  "cpu",   "memory", "gpu",  "disk",
                                            "net",     "sensors", "battery", "volume",
                                            "brightness", "top", "tasks", "tray"};
    std::vector<PanelConfig> panels;
    panels.reserve(std::size(kinds));
    for (const char *kind : kinds) {
        PanelConfig panel = defaultPanelConfig();
        panel.kind = kind;
        if (std::string_view(kind) == "sensors")
            panel.interval = 5.0;
        else if (std::string_view(kind) == "cpu" || std::string_view(kind) == "memory" ||
                 std::string_view(kind) == "gpu" || std::string_view(kind) == "disk" ||
                 std::string_view(kind) == "top")
            panel.interval = 2.0;
        else if (std::string_view(kind) == "battery")
            panel.interval = 10.0;
        else
            panel.interval = 1.0;
        panels.push_back(std::move(panel));
    }
    return panels;
}

Config defaultConfig() {
    Config config;
    config.panel = defaultPanels();
    return config;
}

// ---- parsing --------------------------------------------------------------

std::optional<TempSensor> parseTempSensor(const toml::table &table, std::string_view prefix,
                                          Diagnostics *diagnostics, bool strict) {
    Reader r(table, diagnostics, std::string(prefix), strict);
    if (!r.has("chip") || !r.has("input")) {
        if (strict && diagnostics)
            diagnostics->add(std::string(prefix) + ": `chip` and `input` are required");
        return std::nullopt;
    }
    auto chip = r.optionalString("chip");
    auto input = r.optionalString("input");
    if (!chip || !input)
        return std::nullopt;
    TempSensor sensor;
    sensor.chip = std::move(*chip);
    sensor.input = std::move(*input);
    sensor.label = r.string("label", sensor.label);
    sensor.color = r.string("color", sensor.color);
    sensor.fanMax = r.number("fan_max", sensor.fanMax);
    return sensor;
}

std::optional<HeaderButton> parseHeaderButton(const toml::table &table, std::string_view prefix,
                                              Diagnostics *diagnostics, bool strict) {
    Reader r(table, diagnostics, std::string(prefix), strict);
    if (!r.has("slot") || !r.has("icon") || !r.has("command")) {
        if (strict && diagnostics)
            diagnostics->add(std::string(prefix) +
                             ": `slot`, `icon` and `command` are required");
        return std::nullopt;
    }
    HeaderButton button;
    button.slot = r.enumeration("slot", button.slot, headerSlotFromToml);
    button.icon = r.string("icon", button.icon);
    button.command = r.string("command", button.command);
    button.color = r.string("color", button.color);
    return button;
}

std::optional<PanelConfig> parsePanel(const toml::table &table, std::string_view prefix,
                                      Diagnostics *diagnostics, bool strict) {
    const toml::node *type = table.get("type");
    if (!type || !type->is_string()) {
        if (strict && diagnostics)
            diagnostics->add(std::string(prefix) + ": `type` is required and must be a string");
        return std::nullopt;
    }
    return parsePanelFields(table, prefix, diagnostics, strict);
}

Config parseConfig(const toml::table &root, Diagnostics *diagnostics, bool strict) {
    Config config = defaultConfig();
    Reader r(root, diagnostics, "", strict);

    config.theme = r.string("theme", config.theme);

    if (const toml::table *bar = section(root, "bar", diagnostics, strict))
        config.bar = parseBar(*bar, diagnostics, strict);

    if (const toml::table *font = section(root, "font", diagnostics, strict)) {
        Reader f(*font, diagnostics, "font", strict);
        config.font.small = f.optionalInt("small");
        config.font.normal = f.optionalInt("normal");
        config.font.large = f.optionalInt("large");
    }

    if (const toml::table *power = section(root, "power", diagnostics, strict)) {
        Reader p(*power, diagnostics, "power", strict);
        config.power.batteryIntervalMultiplier =
            p.number("battery_interval_multiplier", config.power.batteryIntervalMultiplier);
    }

    if (const toml::table *tray = section(root, "tray", diagnostics, strict)) {
        Reader t(*tray, diagnostics, "tray", strict);
        config.tray.columns = t.intValue("columns", config.tray.columns);
        config.tray.iconSize = t.intValue("icon_size", config.tray.iconSize);
    }

    parseTemp(root, config, diagnostics, strict);

    if (const toml::table *weather = section(root, "weather", diagnostics, strict)) {
        Reader w(*weather, diagnostics, "weather", strict);
        config.weather.location = w.string("location", config.weather.location);
        config.weather.units = w.string("units", config.weather.units);
        config.weather.intervalMin = w.number("interval_min", config.weather.intervalMin);
        config.weather.showCondition =
            w.boolean("show_condition", config.weather.showCondition);
    }

    if (const toml::table *mail = section(root, "mail", diagnostics, strict)) {
        Reader m(*mail, diagnostics, "mail", strict);
        config.mail.dir = m.string("dir", config.mail.dir);
        config.mail.command = m.string("command", config.mail.command);
        config.mail.intervalS = m.number("interval_s", config.mail.intervalS);
    }

    parseHeader(root, config, diagnostics, strict);

    if (const toml::table *actions = section(root, "actions", diagnostics, strict)) {
        Reader a(*actions, diagnostics, "actions", strict);
        config.actions.lock = a.string("lock", config.actions.lock);
        config.actions.logout = a.string("logout", config.actions.logout);
        config.actions.reboot = a.string("reboot", config.actions.reboot);
        config.actions.shutdown = a.string("shutdown", config.actions.shutdown);
        config.actions.mixer = a.string("mixer", config.actions.mixer);
    }

    if (const toml::table *switcher = section(root, "theme_switch", diagnostics, strict)) {
        Reader s(*switcher, diagnostics, "theme_switch", strict);
        config.themeSwitch.autoSwitch = s.boolean("auto", config.themeSwitch.autoSwitch);
        config.themeSwitch.light = s.string("light", config.themeSwitch.light);
        config.themeSwitch.dark = s.string("dark", config.themeSwitch.dark);
    }

    if (const toml::table *defaults = section(root, "graph_defaults", diagnostics, strict)) {
        Reader d(*defaults, diagnostics, "graph_defaults", strict);
        config.graphDefaults.graphHeight = d.intValue("graph_height", config.graphDefaults.graphHeight);
        config.graphDefaults.graphWindow = d.number("graph_window", config.graphDefaults.graphWindow);
        config.graphDefaults.graphWidth = d.intValue("graph_width", config.graphDefaults.graphWidth);
    }

    parsePanels(root, config, diagnostics, strict);
    return config;
}

Config parseConfigText(std::string_view text, Diagnostics *diagnostics, bool strict) {
    try {
        const toml::table root = toml::parse(text, "config.toml");
        return parseConfig(root, diagnostics, strict);
    } catch (const toml::parse_error &error) {
        if (strict && diagnostics)
            diagnostics->add(std::string(error.description()));
        return defaultConfig();
    }
}

// ---- serialization --------------------------------------------------------

toml::table toToml(const TempSensor &sensor) {
    toml::table table;
    table.insert("chip", sensor.chip);
    table.insert("input", sensor.input);
    if (!sensor.label.empty())
        table.insert("label", sensor.label);
    if (!sensor.color.empty())
        table.insert("color", sensor.color);
    if (sensor.fanMax != 0.0)
        table.insert("fan_max", sensor.fanMax);
    return table;
}

toml::table toToml(const HeaderButton &button) {
    toml::table table;
    table.insert("slot", std::string(tomlName(button.slot)));
    table.insert("icon", button.icon);
    table.insert("command", button.command);
    if (!button.color.empty())
        table.insert("color", button.color);
    return table;
}

toml::table toToml(const BarConfig &bar) {
    toml::table table;
    table.insert("edge", std::string(tomlName(bar.edge)));
    table.insert("thickness", bar.thickness);
    if (bar.length.full)
        table.insert("length", std::string("full"));
    else
        table.insert("length", bar.length.px);
    table.insert("align", std::string(tomlName(bar.align)));
    table.insert("layer", std::string(tomlName(bar.layer)));
    table.insert("monitor", bar.monitor);
    table.insert("smooth", bar.smooth);
    table.insert("smooth_battery", bar.smoothBattery);
    table.insert("meter_thickness", bar.meterThickness);
    table.insert("graph_gamma", bar.graphGamma);
    table.insert("opacity", bar.opacity);
    table.insert("reverse", bar.reverse);
    table.insert("corner_radius", bar.cornerRadius);
    table.insert("corner_mode", std::string(tomlName(bar.cornerMode)));
    table.insert("floating", bar.floating);
    table.insert("x", bar.x);
    table.insert("y", bar.y);
    if (bar.followThemeCharts)
        table.insert("follow_theme_charts", *bar.followThemeCharts);
    return table;
}

toml::table toToml(const PanelConfig &panel) {
    toml::table table;
    table.insert("type", panel.kind);
    table.insert("interval", panel.interval);
    if (panel.barInterval)
        table.insert("bar_interval", *panel.barInterval);
    if (panel.barEmaPeriod)
        table.insert("bar_ema_period", static_cast<std::int64_t>(*panel.barEmaPeriod));
    if (panel.graphScale)
        table.insert("graph_scale", std::string(tomlName(*panel.graphScale)));
    if (panel.graphScaleMax)
        table.insert("graph_scale_max", *panel.graphScaleMax);
    if (panel.graphFixedGrids && *panel.graphFixedGrids > 0)
        table.insert("graph_fixed_grids", *panel.graphFixedGrids);
    if (panel.cpuStack)
        table.insert("cpu_stack", *panel.cpuStack);
    if (panel.omitNice)
        table.insert("omit_nice", *panel.omitNice);
    if (panel.textFormat)
        table.insert("text_format", *panel.textFormat);
    if (panel.warnAbove)
        table.insert("warn_above", *panel.warnAbove);
    if (panel.alarmAbove)
        table.insert("alarm_above", *panel.alarmAbove);
    if (panel.warnBelow)
        table.insert("warn_below", *panel.warnBelow);
    if (panel.alarmBelow)
        table.insert("alarm_below", *panel.alarmBelow);
    table.insert("graph", panel.graph);
    table.insert("show_capacity", panel.showCapacity);
    table.insert("show_disk_total", panel.showDiskTotal);
    table.insert("core", panel.core);
    table.insert("show_hostname", panel.showHostname);
    table.insert("short_hostname", panel.shortHostname);
    table.insert("show_kernel", panel.showKernel);
    table.insert("host_above_clock", panel.hostAboveClock);
    table.insert("hostname_font", std::string(tomlName(panel.hostnameFont)));
    table.insert("kernel_font", std::string(tomlName(panel.kernelFont)));
    table.insert("kernel_format", std::string(tomlName(panel.kernelFormat)));
    table.insert("hostname_color", std::string(tomlName(panel.hostnameColor)));
    table.insert("kernel_color", std::string(tomlName(panel.kernelColor)));
    table.insert("show_label", panel.showLabel);
    if (panel.overlayText)
        table.insert("overlay_text", *panel.overlayText);
    if (panel.overlayTextCorner)
        table.insert("overlay_text_corner", std::string(tomlName(*panel.overlayTextCorner)));
    if (panel.netLeds)
        table.insert("net_leds", std::string(tomlName(*panel.netLeds)));
    if (panel.showIcon)
        table.insert("show_icon", *panel.showIcon);
    if (panel.showBar)
        table.insert("show_bar", *panel.showBar);
    if (panel.graphHeight)
        table.insert("graph_height", *panel.graphHeight);
    if (panel.graphWindow)
        table.insert("graph_window", *panel.graphWindow);
    if (panel.graphWidth)
        table.insert("graph_width", *panel.graphWidth);
    if (panel.count)
        table.insert("count", static_cast<std::int64_t>(*panel.count));
    table.insert("show_load", panel.showLoad);
    if (panel.scrollStep)
        table.insert("scroll_step", *panel.scrollStep);
    if (panel.timeFormat)
        table.insert("time_format", *panel.timeFormat);
    if (panel.dateFormat)
        table.insert("date_format", *panel.dateFormat);
    if (panel.humanReadable)
        table.insert("human_readable", *panel.humanReadable);
    table.insert("icons_only", panel.iconsOnly);
    if (panel.columns)
        table.insert("columns", *panel.columns);
    if (panel.iconSize)
        table.insert("icon_size", *panel.iconSize);
    return table;
}

toml::table toToml(const Config &config) {
    toml::table root;
    root.insert("theme", config.theme);
    root.insert("bar", toToml(config.bar));

    toml::table font;
    if (config.font.small)
        font.insert("small", *config.font.small);
    if (config.font.normal)
        font.insert("normal", *config.font.normal);
    if (config.font.large)
        font.insert("large", *config.font.large);
    root.insert("font", std::move(font));

    toml::table power;
    power.insert("battery_interval_multiplier", config.power.batteryIntervalMultiplier);
    root.insert("power", std::move(power));

    toml::table tray;
    tray.insert("columns", config.tray.columns);
    tray.insert("icon_size", config.tray.iconSize);
    root.insert("tray", std::move(tray));

    toml::table temp;
    toml::array sensors;
    for (const TempSensor &sensor : config.temp.sensors)
        sensors.push_back(toToml(sensor));
    temp.insert("sensor", std::move(sensors));
    root.insert("temp", std::move(temp));

    toml::table weather;
    weather.insert("location", config.weather.location);
    weather.insert("units", config.weather.units);
    weather.insert("interval_min", config.weather.intervalMin);
    weather.insert("show_condition", config.weather.showCondition);
    root.insert("weather", std::move(weather));

    toml::table mail;
    mail.insert("dir", config.mail.dir);
    mail.insert("command", config.mail.command);
    mail.insert("interval_s", config.mail.intervalS);
    root.insert("mail", std::move(mail));

    toml::array buttons;
    for (const HeaderButton &button : config.header)
        buttons.push_back(toToml(button));
    root.insert("header_button", std::move(buttons));

    toml::table actions;
    actions.insert("lock", config.actions.lock);
    actions.insert("logout", config.actions.logout);
    actions.insert("reboot", config.actions.reboot);
    actions.insert("shutdown", config.actions.shutdown);
    actions.insert("mixer", config.actions.mixer);
    root.insert("actions", std::move(actions));

    toml::table switcher;
    switcher.insert("auto", config.themeSwitch.autoSwitch);
    switcher.insert("light", config.themeSwitch.light);
    switcher.insert("dark", config.themeSwitch.dark);
    root.insert("theme_switch", std::move(switcher));

    const MonitoringDefaults defaultGraphDefaults;
    if (!(config.graphDefaults == defaultGraphDefaults)) {
        toml::table defaults;
        if (config.graphDefaults.graphHeight != defaultGraphDefaults.graphHeight)
            defaults.insert("graph_height", config.graphDefaults.graphHeight);
        if (config.graphDefaults.graphWindow != defaultGraphDefaults.graphWindow)
            defaults.insert("graph_window", config.graphDefaults.graphWindow);
        if (config.graphDefaults.graphWidth != defaultGraphDefaults.graphWidth)
            defaults.insert("graph_width", config.graphDefaults.graphWidth);
        root.insert("graph_defaults", std::move(defaults));
    }

    toml::array panels;
    for (const PanelConfig &panel : config.panel)
        panels.push_back(toToml(panel));
    root.insert("panel", std::move(panels));
    return root;
}

std::string toTomlText(const toml::table &table) {
    std::ostringstream out;
    out << table;
    return out.str();
}

std::string toTomlText(const Config &config) { return toTomlText(toToml(config)); }

// ---- paths and files ------------------------------------------------------

std::filesystem::path configDir() { return configHome() / "xerotop-qt"; }

std::filesystem::path configPath() { return configDir() / "config.toml"; }

std::filesystem::path backupPath() {
    std::filesystem::path path = configPath();
    path += ".bak";
    return path;
}

std::filesystem::path themesDir() { return configDir() / "themes"; }

bool importLegacyConfig() {
    std::error_code error;
    if (std::filesystem::exists(configPath(), error))
        return false;
    const std::filesystem::path legacy = configHome() / "xerotop";
    if (!std::filesystem::exists(legacy / "config.toml", error))
        return false;
    std::filesystem::create_directories(configDir(), error);
    if (error)
        return false;
    std::filesystem::copy_file(legacy / "config.toml", configPath(),
                               std::filesystem::copy_options::overwrite_existing, error);
    if (error)
        return false;
    if (std::filesystem::exists(legacy / "themes", error)) {
        std::filesystem::copy(legacy / "themes", themesDir(),
                              std::filesystem::copy_options::recursive |
                                  std::filesystem::copy_options::overwrite_existing,
                              error);
    }
    return true;
}

namespace {

constexpr std::string_view kDefaultToml = R"TOML(# xerotop-qt — system monitor config (TOML, stable by design)

# Visual theme (colors + font). "default" = built-in; any other name loads
# ~/.config/xerotop-qt/themes/<name>.toml. Edit colors live in the prefs GUI.
theme = "default"

[bar]
edge = "right"      # left | right | top | bottom  (left/right = vertical bar)
thickness = 150     # px: width for vertical bars, height for horizontal
length = "full"     # "full"/"max" to fill the edge, or a pixel count (e.g. 600)
align = "center"    # start | center | end  (only used when length is fixed)
layer = "top"       # top | bottom | background | overlay  (bottom = windows over bar)
monitor = "auto"      # connector name (e.g. "DP-1", "eDP-1") or "auto"
reverse = false     # reverse panel order (handy on horizontal bars: clock at the end)
smooth = true       # continuous graph scrolling on AC; false = stepped (less battery)
smooth_battery = false  # smooth scrolling while on battery (default off = no per-frame wakeups)
graph_gamma = 1.0   # autoscaled-graph spikiness; 1.0 = ewwii, >1 sharper peaks
opacity = 0.88      # background opacity: 0.0 transparent .. 1.0 opaque
corner_radius = 0   # px; 0 = square corners
corner_mode = "uniform"  # uniform | oppositeedges | edgeaware
                         #   oppositeedges = both corners away from the docked edge
                         #   edgeaware     = only corners touching no screen edge
floating = false     # true = free-floating bar; drag it anywhere (edge = orientation)
x = 0                # top-left within the monitor while floating
y = 0
# follow_theme_charts = false  # opt in to the theme's [graph] scale_profile

[power]
# On battery, multiply every panel's update interval by this (saves wakeups).
battery_interval_multiplier = 2.0

[tray]
columns = 8         # max tray icons per row before wrapping
icon_size = 18      # tray icon size in px

# Header buttons run these on click (one-shot, not polled).
[actions]
lock = "loginctl lock-session"
logout = "loginctl terminate-session \"$XDG_SESSION_ID\""
reboot = "systemctl reboot"
shutdown = "systemctl poweroff"
mixer = "pavucontrol"   # launched when the volume meter is right-clicked

# Panels render top-to-bottom (vertical) or left-to-right (horizontal).
# interval is seconds and may be fractional (e.g. 0.5 = 2 samples/sec).
[[panel]]
type = "header"            # power button | clock | lock button
interval = 1
time_format = "%I:%M %p"   # 12-hour AM/PM; use "%H:%M" for 24-hour
date_format = "%a %d %b"

[[panel]]
type = "cpu"
interval = 2
graph = true
# show_bar = true     # horizontal usage bar below the graph (optional)
# graph_height = 24  # px (optional)
# graph_window = 60  # seconds of history shown (optional)
# graph_width  = 80  # px, horizontal bars only (fixed so values can't resize it)
# graph_scale = "gkrellm"   # current | gkrellm | krellix (per-panel override)
# graph_scale_max = 0      # optional cap on the scale top (% or KiB/s); 0 = none
# graph_fixed_grids = 0    # GKrellM Number of Grids: 0 = auto, 1-5 = fixed
# cpu_stack = false        # stacked user/sys/nice CPU chart (rebuilds the panel)
# omit_nice = false        # only used with cpu_stack
# text_format = "$T"       # GKrellM-style reading tokens (unset = current text)
# warn_above = 0           # alert thresholds (unset = no checks)
# alarm_above = 0
# warn_below = 0
# alarm_below = 0
# overlay_text_corner = "bottom-right"  # auto | top/bottom-left/center/right

[[panel]]
type = "memory"
interval = 2
graph = true
# overlay_text_corner = "bottom-right"  # inherited from the theme when unset

[[panel]]
type = "gpu"
interval = 2
graph = true
# overlay_text = true  # draw the VRAM reading over the graph (default: below)
# overlay_text_corner = "bottom-left"  # inherited from the theme when unset

[[panel]]
type = "disk"
interval = 2
graph = true
# overlay_text = true  # draw the R/W reading over the lower graph (default: below)
# overlay_text_corner = "bottom-left"  # inherited from the theme when unset

[[panel]]
type = "net"
interval = 1
graph = true
# net_leds = "dots"     # auto (image decal, default) | off | dots | rect
# overlay_text_corner = "bottom-right"  # inherited from the theme when unset

[[panel]]
type = "sensors"
interval = 5
graph = true

[[panel]]
type = "battery"
interval = 10

[[panel]]
type = "volume"
interval = 1

[[panel]]
type = "brightness"
interval = 1

[[panel]]
type = "top"
interval = 3
# count = 5          # processes shown
# columns = 1        # horizontal bars: items per column before wrapping
# show_label = true  # the "TOP" header

[[panel]]
type = "tasks"      # open windows via wlr-foreign-toplevel
# icons_only = false # true = dock-style icon grid (titles on hover), no text
# columns = 1        # icons per row before wrapping (icons_only mode)
# icon_size = 16     # app-icon size in px
# show_label = true  # the "TASKS" header row

[[panel]]
type = "tray"       # system tray (StatusNotifier)
)TOML";

} // namespace

std::string_view defaultConfigToml() { return kDefaultToml; }

Config loadConfig(Diagnostics *diagnostics) {
    const std::filesystem::path path = configPath();
    std::error_code error;
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        std::filesystem::create_directories(path.parent_path(), error);
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << kDefaultToml;
        output.close();
        Diagnostics strictDiagnostics;
        return parseConfigText(kDefaultToml, diagnostics ? diagnostics : &strictDiagnostics, true);
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();

    Diagnostics strictDiagnostics;
    Config strict = parseConfigText(text, &strictDiagnostics, true);
    if (strictDiagnostics.ok())
        return strict;

    std::filesystem::copy_file(path, backupPath(),
                               std::filesystem::copy_options::overwrite_existing, error);
    if (diagnostics) {
        for (const std::string &message : strictDiagnostics.errors)
            diagnostics->add(message);
    }
    return parseConfigText(text, nullptr, false);
}

SaveResult saveConfigText(std::string_view editedToml) {
    Diagnostics diagnostics;
    parseConfigText(editedToml, &diagnostics, true);
    if (!diagnostics.ok())
        return SaveResult{false, joinErrors(diagnostics), {}};

    const std::filesystem::path path = configPath();
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return SaveResult{false, error.message(), {}};
    if (std::filesystem::exists(path, error)) {
        std::filesystem::copy_file(path, backupPath(),
                                   std::filesystem::copy_options::overwrite_existing, error);
    }

    const std::filesystem::path temp = path.parent_path() / (".config.toml.tmp");
    {
        std::ofstream output(temp, std::ios::binary | std::ios::trunc);
        if (!output)
            return SaveResult{false, "cannot open temporary config file", {}};
        output << editedToml;
        if (!output) {
            std::filesystem::remove(temp, error);
            return SaveResult{false, "cannot write config", {}};
        }
    }
    std::filesystem::rename(temp, path, error);
    if (error) {
        std::filesystem::remove(temp, error);
        return SaveResult{false, "cannot replace config: " + error.message(), {}};
    }
    return SaveResult{true, {}, path};
}

SaveResult saveBarPlacement(bool floating, int x, int y) {
    toml::table bar;
    bar.insert("floating", floating);
    bar.insert("x", x);
    bar.insert("y", y);
    toml::table patch;
    patch.insert("bar", std::move(bar));

    const std::filesystem::path path = configPath();
    std::error_code error;
    if (!std::filesystem::exists(path, error)) {
        Config fresh = defaultConfig();
        fresh.bar.floating = floating;
        fresh.bar.x = x;
        fresh.bar.y = y;
        return saveConfigText(toTomlText(fresh));
    }

    std::ifstream input(path, std::ios::binary);
    if (!input)
        return SaveResult{false, "cannot read config", {}};
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string merged = mergeConfigText(buffer.str(), toTomlText(patch));
    return saveConfigText(merged);
}

} // namespace xerotop
