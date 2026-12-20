#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>

#include "alerts.h"
#include "chart_scale.h"
#include "config.h"
#include "header.h"
#include "merge.h"
#include "palette.h"
#include "panel_kinds.h"
#include "sensors.h"
#include "text_format.h"
#include "theme.h"
#include "tier.h"

namespace {

using namespace xerotop;

int g_failures = 0;

void fail(const char *file, int line, const std::string &message) {
    std::cerr << file << ':' << line << ": " << message << '\n';
    ++g_failures;
}

#define CHECK(condition)                                                                          \
    do {                                                                                         \
        if (!(condition))                                                                        \
            fail(__FILE__, __LINE__, "check failed: " #condition);                               \
    } while (false)

#define CHECK_EQ(a, b)                                                                            \
    do {                                                                                         \
        const auto &_a = (a);                                                                    \
        const auto &_b = (b);                                                                    \
        if (!(_a == _b))                                                                         \
            fail(__FILE__, __LINE__, std::string("check failed: " #a " == " #b));               \
    } while (false)

std::string fixture(std::string_view name) {
    std::ifstream input(std::filesystem::path(XEROTOP_SOURCE_DIR) / "cpp/common/tests/fixtures" /
                            std::string(name),
                        std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

double panelInterval(const Config &config, std::string_view kind) {
    for (const PanelConfig &panel : config.panel) {
        if (panel.kind == kind)
            return panel.interval;
    }
    return -1.0;
}

void testDefaults() {
    const Config config = defaultConfig();
    CHECK_EQ(config.theme, std::string("default"));
    CHECK_EQ(config.panel.size(), std::size_t(13));
    CHECK_EQ(config.panel.front().kind, std::string("header"));
    CHECK_EQ(config.panel.back().kind, std::string("tray"));
    CHECK_EQ(config.bar.thickness, 150);
    CHECK_EQ(config.bar.length, BarLength::fullLength());
    CHECK_EQ(config.bar.monitor, std::string("auto"));
    CHECK_EQ(config.actions.mixer, std::string("pavucontrol"));
    CHECK_EQ(panelInterval(config, "cpu"), 2.0);
    CHECK_EQ(panelInterval(config, "top"), 2.0);
    CHECK_EQ(panelInterval(config, "battery"), 10.0);
    CHECK_EQ(panelInterval(config, "sensors"), 5.0);

    Diagnostics diagnostics;
    const Config empty = parseConfig(toml::table{}, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(empty, config);
}

void testStarterDocument() {
    const std::string rustDefault = fixture("rust_default_config.toml");
    Diagnostics diagnostics;
    const Config config = parseConfigText(rustDefault, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.theme, std::string("default"));
    CHECK_EQ(config.panel.size(), std::size_t(13));
    CHECK_EQ(panelInterval(config, "cpu"), 2.0);
    CHECK_EQ(panelInterval(config, "battery"), 10.0);
    CHECK_EQ(panelInterval(config, "top"), 3.0);
    CHECK_EQ(panelInterval(config, "net"), 1.0);
    CHECK_EQ(config.panel.front().timeFormat, std::string("%I:%M %p"));
    CHECK_EQ(config.bar.opacity, 0.88);

    Diagnostics starterDiagnostics;
    const Config starter = parseConfigText(defaultConfigToml(), &starterDiagnostics, true);
    CHECK(starterDiagnostics.ok());
    CHECK_EQ(starter, config);

    // First-run defaults come from the starter document, so `top` is 3 s.
    CHECK_EQ(panelInterval(starter, "top"), 3.0);
}

void testGlobalGraphDefaults() {
    Diagnostics diagnostics;
    const Config config = parseConfigText(
        "[graph_defaults]\ngraph_height = 42\ngraph_window = 90.0\ngraph_width = 120\n"
        "[[panel]]\ntype = \"cpu\"\ngraph_height = 55\n",
        &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.graphDefaults.graphHeight, 42);
    CHECK_EQ(config.graphDefaults.graphWindow, 90.0);
    CHECK_EQ(config.graphDefaults.graphWidth, 120);
    CHECK_EQ(config.panel.front().graphHeight.value(), 55);

    Diagnostics roundTripDiagnostics;
    const Config roundTrip = parseConfigText(toTomlText(config), &roundTripDiagnostics, true);
    CHECK(roundTripDiagnostics.ok());
    CHECK_EQ(roundTrip.graphDefaults, config.graphDefaults);
    CHECK_EQ(roundTrip.panel.front().graphHeight, config.panel.front().graphHeight);

    // Legacy panel overrides remain intact, while panels without overrides
    // inherit the shared values at runtime.
    const Config legacy = parseConfigText(
        "[[panel]]\ntype = \"cpu\"\ngraph_height = 31\n", &diagnostics, true);
    CHECK_EQ(legacy.panel.front().graphHeight.value(), 31);
    CHECK_EQ(legacy.graphDefaults.graphHeight, 0);

    // Unset defaults stay absent in the serialized config.
    CHECK(toTomlText(defaultConfig()).find("[graph_defaults]") == std::string::npos);
}

void testFloatingBarConfig() {
    Config config = defaultConfig();
    config.bar.floating = true;
    config.bar.x = 320;
    config.bar.y = 48;

    Diagnostics diagnostics;
    const Config roundTripped = parseConfigText(toTomlText(config), &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(roundTripped.bar.floating, true);
    CHECK_EQ(roundTripped.bar.x, 320);
    CHECK_EQ(roundTripped.bar.y, 48);
    CHECK_EQ(roundTripped, config);

    Diagnostics sparseDiagnostics;
    const Config sparse = parseConfigText("[bar]\nfloating = true\nx = -40\n",
                                          &sparseDiagnostics, true);
    CHECK(sparseDiagnostics.ok());
    CHECK_EQ(sparse.bar.floating, true);
    CHECK_EQ(sparse.bar.x, -40);
    CHECK_EQ(sparse.bar.y, 0);
}

void testTolerantParsing() {
    Diagnostics diagnostics;
    const Config config = parseConfigText(fixture("tolerant_config.toml"), &diagnostics, true);
    CHECK(diagnostics.ok());

    CHECK_EQ(config.theme, std::string("gkrellm"));
    CHECK_EQ(config.bar.edge, Edge::Top);
    CHECK_EQ(config.bar.thickness, 42);
    CHECK_EQ(config.bar.length, BarLength::pixels(600));
    CHECK_EQ(config.bar.align, Align::End);
    CHECK_EQ(config.bar.layer, Layer::Bottom);
    CHECK_EQ(config.bar.monitor, std::string("1"));
    CHECK_EQ(config.bar.smooth, false);
    CHECK_EQ(config.bar.smoothBattery, true);
    CHECK_EQ(config.bar.reverse, true);
    CHECK_EQ(config.bar.cornerRadius, 8);
    CHECK_EQ(config.bar.cornerMode, CornerMode::EdgeAware);
    CHECK_EQ(config.bar.opacity, 0.5);

    CHECK_EQ(config.font.small, std::optional<int>(9));
    CHECK_EQ(config.font.normal, std::nullopt);
    CHECK_EQ(config.font.large, std::optional<int>(20));
    CHECK_EQ(config.power.batteryIntervalMultiplier, 3.5);

    CHECK_EQ(config.temp.sensors.size(), std::size_t(2));
    CHECK_EQ(config.temp.sensors[0].label, std::string("cpu"));
    CHECK_EQ(config.temp.sensors[1].fanMax, 1800.0);

    CHECK_EQ(config.header.size(), std::size_t(2));
    CHECK_EQ(config.header[0].slot, HeaderSlot::TimeLeft);
    CHECK_EQ(config.header[1].slot, HeaderSlot::DateRight);
    CHECK_EQ(config.header[1].command, std::string("lock"));
    CHECK_EQ(config.header[1].color, std::string());

    CHECK_EQ(config.themeSwitch.autoSwitch, true);
    CHECK_EQ(config.themeSwitch.light, std::string("breeze-light"));

    CHECK_EQ(config.panel.size(), std::size_t(4));
    CHECK_EQ(config.panel[0].kind, std::string("clock"));
    CHECK_EQ(config.panel[0].interval, 0.5);
    CHECK_EQ(config.panel[0].showLabel, false);
    CHECK_EQ(config.panel[1].core, 0);
    CHECK_EQ(config.panel[2].count, std::optional<std::size_t>(7));
    CHECK_EQ(config.panel[2].columns, std::optional<int>(2));
    CHECK_EQ(config.panel[2].showLoad, true);
    CHECK_EQ(config.panel[3].humanReadable, std::optional<bool>(false));
    CHECK_EQ(config.panel[3].graphHeight, std::optional<int>(30));
    CHECK_EQ(config.panel[3].graphWindow, std::optional<double>(90.5));
    CHECK_EQ(config.panel[3].graphWidth, std::optional<int>(80));

    Diagnostics roundTripDiagnostics;
    const Config roundTripped =
        parseConfigText(toTomlText(config), &roundTripDiagnostics, true);
    CHECK(roundTripDiagnostics.ok());
    CHECK_EQ(roundTripped, config);
}

void testUptimeIconOption() {
    Diagnostics diagnostics;
    const Config config = parseConfigText(
        "[[panel]]\ntype = \"uptime\"\nshow_icon = false\nshow_load = true\n", &diagnostics,
        true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.panel.size(), std::size_t(1));
    CHECK_EQ(config.panel[0].showIcon, std::optional<bool>(false));

    // Only an explicitly configured icon state is written back, so saving a
    // config that never mentions it leaves the key out.
    const std::string text = toTomlText(config);
    CHECK(text.find("show_icon = false") != std::string::npos);
    const Config roundTripped = parseConfigText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(roundTripped, config);

    const Config defaults = parseConfigText("[[panel]]\ntype = \"uptime\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(defaults.panel[0].showIcon, std::nullopt);
    CHECK(toTomlText(defaults).find("show_icon") == std::string::npos);
}

void testPanelTextOverlay() {
    Diagnostics diagnostics;
    const Config config =
        parseConfigText("[[panel]]\ntype = \"gpu\"\noverlay_text = true\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.panel.size(), std::size_t(1));
    CHECK_EQ(config.panel[0].overlayText, std::optional<bool>(true));

    // Absent keeps the reading below the graph and stays out of the saved file.
    const std::string text = toTomlText(config);
    CHECK(text.find("overlay_text = true") != std::string::npos);
    const Config roundTripped = parseConfigText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(roundTripped, config);

    const Config defaults =
        parseConfigText("[[panel]]\ntype = \"gpu\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(defaults.panel[0].overlayText, std::nullopt);
    CHECK(toTomlText(defaults).find("overlay_text") == std::string::npos);
}

void testOverlayTextCorner() {
    Diagnostics diagnostics;
    const Config config = parseConfigText("[[panel]]\ntype = \"gpu\"\noverlay_text = true\n"
                                          "overlay_text_corner = \"top-left\"\n",
                                          &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.panel.size(), std::size_t(1));
    CHECK_EQ(config.panel[0].overlayTextCorner,
             std::optional<OverlayTextCorner>(OverlayTextCorner::TopLeft));

    // Only an explicitly configured corner is written back.
    const std::string text = toTomlText(config);
    CHECK(text.find("overlay_text_corner = 'top-left'") != std::string::npos);
    const Config roundTripped = parseConfigText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(roundTripped, config);

    const Config defaults = parseConfigText("[[panel]]\ntype = \"gpu\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(defaults.panel[0].overlayTextCorner, std::nullopt);
    CHECK(toTomlText(defaults).find("overlay_text_corner") == std::string::npos);

    diagnostics = Diagnostics{};
    const Config invalid = parseConfigText(
        "[[panel]]\ntype = \"gpu\"\noverlay_text_corner = \"sideways\"\n", &diagnostics, true);
    CHECK(!diagnostics.ok());
    CHECK_EQ(invalid.panel[0].overlayTextCorner, std::nullopt);

    diagnostics = Diagnostics{};
    const Theme theme = parseThemeText("chart_text_corner = \"bottom-center\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(theme.chartTextCorner,
             std::optional<OverlayTextCorner>(OverlayTextCorner::BottomCenter));
    const std::string themeText = toTomlText(theme);
    CHECK(themeText.find("chart_text_corner = 'bottom-center'") != std::string::npos);
    const Theme themeRoundTrip = parseThemeText(themeText, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(themeRoundTrip, theme);

    const Theme autoTheme =
        parseThemeText("chart_text_corner = \"auto\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(autoTheme.chartTextCorner,
             std::optional<OverlayTextCorner>(OverlayTextCorner::Auto));
    CHECK(toTomlText(autoTheme).find("chart_text_corner") == std::string::npos);

    diagnostics = Diagnostics{};
    const Theme badTheme =
        parseThemeText("chart_text_corner = \"middle\"\n", &diagnostics, true);
    CHECK(!diagnostics.ok());
    CHECK_EQ(badTheme.chartTextCorner, std::nullopt);
}

void testNetLedModeConfig() {
    Diagnostics diagnostics;
    Config config = parseConfigText(
        "[[panel]]\ntype = \"net\"\nnet_leds = \"dots\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.panel.size(), std::size_t{1});
    CHECK_EQ(config.panel[0].netLeds, std::optional<NetLedMode>(NetLedMode::Dots));
    CHECK(toTomlText(config).find("net_leds = 'dots'") != std::string::npos);

    diagnostics = Diagnostics{};
    Config rect = parseConfigText(
        "[[panel]]\ntype = \"net\"\nnet_leds = \"rect\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(rect.panel.size(), std::size_t{1});
    CHECK_EQ(rect.panel[0].netLeds, std::optional<NetLedMode>(NetLedMode::Rect));

    // Backward compat: old "painted" value maps to dots.
    diagnostics = Diagnostics{};
    Config legacy = parseConfigText(
        "[[panel]]\ntype = \"net\"\nnet_leds = \"painted\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(legacy.panel.size(), std::size_t{1});
    CHECK_EQ(legacy.panel[0].netLeds, std::optional<NetLedMode>(NetLedMode::Dots));

    diagnostics = Diagnostics{};
    const Config off = parseConfigText(
        "[[panel]]\ntype = \"net\"\nnet_leds = \"off\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(off.panel[0].netLeds, std::optional<NetLedMode>(NetLedMode::Off));
    CHECK(toTomlText(off).find("net_leds = 'off'") != std::string::npos);

    diagnostics = Diagnostics{};
    const Config defaults = parseConfigText("[[panel]]\ntype = \"net\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(defaults.panel[0].netLeds, std::nullopt);
    CHECK(toTomlText(defaults).find("net_leds") == std::string::npos);

    diagnostics = Diagnostics{};
    const Config invalid = parseConfigText(
        "[[panel]]\ntype = \"net\"\nnet_leds = \"blink\"\n", &diagnostics, true);
    CHECK(!diagnostics.ok());
    CHECK_EQ(invalid.panel[0].netLeds, std::nullopt);
}

void testStrictAndLenientFailures() {
    {
        Diagnostics diagnostics;
        const Config config = parseConfigText("[bar]\nthickness = \"huge\"\n", &diagnostics, true);
        CHECK(!diagnostics.ok());
        CHECK_EQ(config.bar.thickness, 150);
    }
    {
        Diagnostics diagnostics;
        const Config config =
            parseConfigText("[bar]\nthickness = \"huge\"\n", &diagnostics, false);
        CHECK(diagnostics.ok());
        CHECK_EQ(config.bar.thickness, 150);
    }
    {
        // The bad field falls back, but every panel survives.
        const std::string text = "[[panel]]\ntype = \"cpu\"\nshow_label = \"x\"\n"
                                 "[[panel]]\ntype = \"cores\"\nshow_label = \"x\"\n"
                                 "[[panel]]\ntype = \"uptime\"\nshow_label = \"x\"\n";
        Diagnostics strictDiagnostics;
        parseConfigText(text, &strictDiagnostics, true);
        CHECK(!strictDiagnostics.ok());

        Diagnostics diagnostics;
        const Config config = parseConfigText(text, &diagnostics, false);
        CHECK(diagnostics.ok());
        CHECK_EQ(config.panel.size(), std::size_t(3));
        CHECK_EQ(config.panel[0].kind, std::string("cpu"));
        CHECK_EQ(config.panel[1].kind, std::string("cores"));
        CHECK_EQ(config.panel[2].kind, std::string("uptime"));
        CHECK_EQ(config.panel[0].showLabel, true);
    }
    {
        // A bad section must not cost the panels.
        const std::string text = "[bar]\nthickness = \"huge\"\n"
                                 "[[panel]]\ntype = \"cpu\"\n"
                                 "[[panel]]\ntype = \"cores\"\n";
        Diagnostics diagnostics;
        const Config config = parseConfigText(text, &diagnostics, false);
        CHECK(diagnostics.ok());
        CHECK_EQ(config.panel.size(), std::size_t(2));
        CHECK_EQ(config.bar.thickness, 150);
    }
    {
        // Unknown enum values are strict errors but lenient defaults.
        Diagnostics strictDiagnostics;
        parseConfigText("[bar]\nedge = \"diagonal\"\n", &strictDiagnostics, true);
        CHECK(!strictDiagnostics.ok());
        Diagnostics diagnostics;
        const Config config = parseConfigText("[bar]\nedge = \"diagonal\"\n", &diagnostics, false);
        CHECK(diagnostics.ok());
        CHECK_EQ(config.bar.edge, Edge::Right);
    }
}

void testEnumAndLengthParsing() {
    const auto bar = [](std::string_view value) {
        Diagnostics diagnostics;
        const Config config = parseConfigText(std::string("[bar]\nlength = ") + std::string(value),
                                              &diagnostics, true);
        CHECK(diagnostics.ok());
        return config.bar.length;
    };
    CHECK_EQ(bar("\"full\""), BarLength::fullLength());
    CHECK_EQ(bar("\"max\""), BarLength::fullLength());
    CHECK_EQ(bar("\"anything\""), BarLength::fullLength());
    CHECK_EQ(bar("600"), BarLength::pixels(600));
    CHECK_EQ(bar("0"), BarLength::fullLength());
    CHECK_EQ(bar("-5"), BarLength::fullLength());

    CHECK_EQ(tomlName(Edge::Bottom), std::string_view("bottom"));
    CHECK_EQ(edgeFromToml("top"), std::optional<Edge>(Edge::Top));
    CHECK_EQ(kernelFormatFromToml("os-short"), std::optional<KernelFormat>(KernelFormat::OsShort));
    CHECK_EQ(cornerModeFromToml("edgeaware"), std::optional<CornerMode>(CornerMode::EdgeAware));
    CHECK_EQ(headerSlotFromToml("time-left"), std::optional<HeaderSlot>(HeaderSlot::TimeLeft));
    CHECK_EQ(layerFromToml("overlay"), std::optional<Layer>(Layer::Overlay));
}

void testThemes() {
    const Theme defaults = defaultTheme();
    CHECK_EQ(defaults.fontFamily, std::string("FiraCode Nerd Font Mono"));
    CHECK_EQ(defaults.background, std::string("#101014"));
    CHECK_EQ(defaults.fontNormal, 12);
    CHECK_EQ(defaults.graphBackgroundOpacity, 0.25);
    CHECK_EQ(defaults.sensors, std::nullopt);
    CHECK_EQ(defaults.header, std::nullopt);

    CHECK_EQ(resolveTheme("default"), defaults);
    CHECK_EQ(resolveTheme("../../etc/passwd"), defaults);
    CHECK_EQ(resolveTheme("not-a-theme"), defaults);

    const Theme gkrellm = resolveTheme("gkrellm");
    CHECK(!(gkrellm == defaults));

    const Theme gkDefault = resolveTheme("gkrellmdefault");
    CHECK(!(gkDefault == defaults));
    CHECK(!(gkDefault == gkrellm));
    CHECK_EQ(gkDefault.background, std::string("#718082"));
    CHECK_EQ(gkDefault.label, std::string("#ffffff"));
    CHECK_EQ(gkDefault.graphBackgroundOpacity, 1.0);

    const std::vector<std::string> names = listThemeNames();
    CHECK(!names.empty());
    CHECK_EQ(names.front(), std::string("default"));
    const auto contains = [&names](std::string_view name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    CHECK(contains("breeze"));
    CHECK(contains("breeze-light"));
    CHECK(contains("gkrellm"));
    CHECK(contains("gkrellmdefault"));
    CHECK(contains("nyz"));

    Diagnostics diagnostics;
    const Theme roundTripped = parseThemeText(toTomlText(gkrellm), &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(roundTripped, gkrellm);

    Theme bundled = defaults;
    bundled.sensors = std::vector<TempSensor>{
        TempSensor{"k10temp", "temp1", "cpu", "#ff0000", 0.0},
    };
    bundled.header = std::vector<HeaderButton>{
        HeaderButton{HeaderSlot::TimeLeft, "X", "@menu", "#ffffff"},
    };
    Diagnostics bundledDiagnostics;
    const Theme bundledRoundTrip =
        parseThemeText(toTomlText(bundled), &bundledDiagnostics, true);
    CHECK(bundledDiagnostics.ok());
    CHECK_EQ(bundledRoundTrip, bundled);
    CHECK_EQ(bundledRoundTrip.sensors, bundled.sensors);
    CHECK_EQ(bundledRoundTrip.header, bundled.header);

    CHECK_EQ(parseHex("#ff8800"), (std::array<int, 3>{255, 136, 0}));
    CHECK_EQ(parseHex("ff8800"), (std::array<int, 3>{255, 136, 0}));
    CHECK_EQ(parseHex("nope"), (std::array<int, 3>{128, 128, 128}));
    CHECK_EQ(parseHex("#fff"), (std::array<int, 3>{128, 128, 128}));
    CHECK_EQ(normalizeHex("nope"), std::string("#808080"));
    CHECK_EQ(lightenHex("#000000", 1.0), std::string("#ffffff"));
    CHECK_EQ(lightenHex("#3366cc", 0.0), std::string("#3366cc"));
    const std::string sanitized = sanitizeFont("Evil\"; } * { color: red; }");
    for (char c : {'"', '\\', ';', '{', '}', '\n', '\r'})
        CHECK(sanitized.find(c) == std::string::npos);

    CHECK(isValidThemeName("nord"));
    CHECK(isValidThemeName("my_theme-2"));
    CHECK(!isValidThemeName(""));
    CHECK(!isValidThemeName("../etc/passwd"));
    CHECK(!isValidThemeName("a/b"));
    CHECK(!isValidThemeName("a.b"));
    CHECK(!isValidThemeName("has space"));

    const Palette palette = defaults.palette();
    CHECK(std::abs(palette.green.r - 0.4) < 0.01);
    CHECK(std::abs(palette.green.g - 1.0) < 0.01);
    CHECK(std::abs(palette.green.a - 0.9) < 0.001);
    const Palette fallback = defaultPalette();
    CHECK(std::abs(fallback.green.r - 0.40) < 1e-9);
    CHECK(std::abs(fallback.amber.g - 0.75) < 1e-9);

    CHECK_EQ(themeColor(defaults, "background"), std::string("#101014"));
    Theme edited = defaults;
    setThemeColor(edited, "background", "#123456");
    CHECK_EQ(edited.background, std::string("#123456"));
    setThemeColor(edited, "unknown", "#ffffff");
    CHECK_EQ(edited.background, std::string("#123456"));
}

void testThemeMetrics() {
    const Theme defaults = defaultTheme();
    CHECK(defaults.metrics == ThemeMetrics{});
    CHECK(defaults.graph == ThemeGraph{});
    CHECK(defaults.meter == ThemeMeter{});
    CHECK_EQ(defaults.metrics.panelPadding, 4);
    CHECK_EQ(defaults.metrics.panelSpacing, 2);
    CHECK_EQ(defaults.metrics.rowSpacing, 4);
    CHECK_EQ(defaults.metrics.chartHeight, 24);
    CHECK_EQ(defaults.metrics.iconWidth, 24);
    CHECK(defaults.meter.style == MeterStyle::Glossy);

    const std::string text = R"(
author = "Tester <t@example.com>"
font_family = "FiraCode Nerd Font Mono"
label_bold = false
value_bold = true
[metrics]
panel_padding = 6
panel_spacing = 3
row_spacing = 5
meter_height = 9
chart_height = 30
chart_grid_lines = 3
chart_grid_width = 2
icon_width = 20
panel_border = 1
rx_led_x = 2
rx_led_y = 7
tx_led_x = -4
tx_led_y = 8
[graph]
grid_color = "#112233"
grid_opacity = 0.4
in_grid_color = "#aabbcc"
out_grid_color = "#ddeeff"
grid_top_bottom = true
line_width = 2
fill_opacity = 0.5
scale_profile = "gkrellm"
[meter]
style = "flat"
track = "#223344"
track_opacity = 0.3
indicator = "#aabbcc"
)";
    Diagnostics diagnostics;
    const Theme parsed = parseThemeText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(parsed.author, std::string("Tester <t@example.com>"));
    Diagnostics roundTripDiag;
    CHECK_EQ(parseThemeText(toTomlText(parsed), &roundTripDiag, true).author,
             std::string("Tester <t@example.com>"));
    CHECK(roundTripDiag.ok());
    CHECK(!parsed.labelBold);
    CHECK(parsed.valueBold);
    CHECK_EQ(parsed.metrics.panelPadding, 6);
    CHECK_EQ(parsed.metrics.panelSpacing, 3);
    CHECK_EQ(parsed.metrics.rowSpacing, 5);
    CHECK_EQ(parsed.metrics.meterHeight, 9);
    CHECK_EQ(parsed.metrics.chartHeight, 30);
    CHECK_EQ(parsed.metrics.chartGridLines, 3);
    CHECK_EQ(parsed.metrics.chartGridWidth, 2);
    CHECK_EQ(parsed.metrics.iconWidth, 20);
    CHECK_EQ(parsed.metrics.panelBorder, 1);
    CHECK_EQ(parsed.metrics.rxLedX, 2);
    CHECK_EQ(parsed.metrics.rxLedY, 7);
    CHECK_EQ(parsed.metrics.txLedX, -4);
    CHECK_EQ(parsed.metrics.txLedY, 8);
    CHECK_EQ(parsed.graph.gridColor, std::string("#112233"));
    CHECK(std::abs(parsed.graph.gridOpacity - 0.4) < 1e-9);
    CHECK_EQ(parsed.graph.inGridColor, std::string("#aabbcc"));
    CHECK_EQ(parsed.graph.outGridColor, std::string("#ddeeff"));
    CHECK(parsed.graph.gridTopBottom);
    CHECK_EQ(parsed.graph.lineWidth, 2);
    CHECK(std::abs(parsed.graph.fillOpacity - 0.5) < 1e-9);
    CHECK(parsed.graph.scaleProfile == ScaleProfile::Gkrellm);
    CHECK(parsed.meter.style == MeterStyle::Flat);
    CHECK_EQ(parsed.meter.track, std::string("#223344"));
    CHECK(std::abs(parsed.meter.trackOpacity - 0.3) < 1e-9);
    CHECK_EQ(parsed.meter.indicator, std::string("#aabbcc"));

    Diagnostics roundDiagnostics;
    const Theme roundTripped = parseThemeText(toTomlText(parsed), &roundDiagnostics, true);
    CHECK(roundDiagnostics.ok());
    CHECK_EQ(roundTripped, parsed);
    CHECK_EQ(roundTripped.metrics, parsed.metrics);
    CHECK_EQ(roundTripped.graph, parsed.graph);
    CHECK_EQ(roundTripped.meter, parsed.meter);
    const Theme slider = parseThemeText("[meter]\nstyle = \"slider\"\n");
    CHECK(slider.meter.style == MeterStyle::Slider);
    CHECK(toTomlText(slider).find("slider") != std::string::npos);
    const Theme shadowTheme = parseThemeText(
        "[text_shadows.label]\ncolor = \"#80112233\"\nx = -2\ny = 3\n"
        "[text_shadows.value]\ncolor = \"#00000080\"\nx = 1\ny = 1\n");
    CHECK_EQ(shadowTheme.textShadows.at("label").color, std::string("#80112233"));
    CHECK_EQ(shadowTheme.textShadows.at("label").x, -2);
    CHECK_EQ(parseThemeText(toTomlText(shadowTheme)), shadowTheme);

    Diagnostics wrongType;
    parseThemeText("[metrics]\npanel_padding = \"wide\"\n", &wrongType, true);
    CHECK(!wrongType.ok());
    const Theme lenient = parseThemeText("[metrics]\npanel_padding = \"wide\"\n", nullptr, false);
    CHECK_EQ(lenient.metrics.panelPadding, 4);

    Diagnostics wrongWeight;
    parseThemeText("label_bold = \"yes\"\n", &wrongWeight, true);
    CHECK(!wrongWeight.ok());
    CHECK(parseThemeText("label_bold = \"yes\"\n").labelBold);

    Diagnostics unknownStyle;
    const Theme fallback = parseThemeText("[meter]\nstyle = \"glow\"\n", &unknownStyle, true);
    CHECK(!unknownStyle.ok());
    CHECK(fallback.meter.style == MeterStyle::Glossy);

    Diagnostics unknownProfile;
    const Theme noProfile =
        parseThemeText("[graph]\nscale_profile = \"other\"\n", &unknownProfile, true);
    CHECK(!unknownProfile.ok());
    CHECK(!noProfile.graph.scaleProfile.has_value());
    CHECK(parseThemeText("[graph]\nscale_profile = \"krellix\"\n")
              .graph.scaleProfile == ScaleProfile::Krellix);

    // Defaults keep the historical flat serialization.
    const std::string defaultsText = toTomlText(defaults);
    CHECK(defaultsText.find("author") == std::string::npos);
    CHECK(defaultsText.find("[metrics]") == std::string::npos);
    CHECK(defaultsText.find("[graph]") == std::string::npos);
    CHECK(defaultsText.find("[meter]") == std::string::npos);
    CHECK(defaults.labelBold);
    CHECK(!defaults.valueBold);
    CHECK(defaultsText.find("label_bold") == std::string::npos);
    CHECK(defaultsText.find("value_bold") == std::string::npos);
}

void testThemeAccents() {
    const Theme defaults = defaultTheme();
    CHECK(defaults.clock.empty());
    CHECK(defaults.clockBold);
    CHECK(defaults.panelBorderColor.empty());
    CHECK(defaults.textMeterBg.empty());

    // Defaults emit no new keys, so existing themes are written back unchanged.
    const std::string defaultsText = toTomlText(defaults);
    for (const char *key : {"clock", "panel_border_color", "panel_border_opacity",
                            "text_meter_bg"})
        CHECK(defaultsText.find(key) == std::string::npos);

    const std::string text = R"(
clock = "#112233"
clock_bold = false
panel_border_color = "#445566"
panel_border_opacity = 0.25
text_meter_bg = "#778899"
text_meter_bg_opacity = 0.75
)";
    Diagnostics diagnostics;
    const Theme parsed = parseThemeText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(parsed.clock, std::string("#112233"));
    CHECK(!parsed.clockBold);
    CHECK_EQ(parsed.panelBorderColor, std::string("#445566"));
    CHECK(std::abs(parsed.panelBorderOpacity - 0.25) < 1e-9);
    CHECK_EQ(parsed.textMeterBg, std::string("#778899"));
    CHECK(std::abs(parsed.textMeterBgOpacity - 0.75) < 1e-9);

    Diagnostics roundDiagnostics;
    CHECK_EQ(parseThemeText(toTomlText(parsed), &roundDiagnostics, true), parsed);
    CHECK(roundDiagnostics.ok());

    for (const char *wrong : {"clock = 1", "clock_bold = \"yes\"", "panel_border_color = 1",
                              "panel_border_opacity = \"half\"", "text_meter_bg = 1",
                              "text_meter_bg_opacity = \"half\""}) {
        Diagnostics strict;
        parseThemeText(wrong, &strict, true);
        CHECK(!strict.ok());
        CHECK_EQ(parseThemeText(wrong), defaults);
    }
}

void testThemeTextLayout() {
    const Theme defaults = defaultTheme();
    CHECK_EQ(defaults.headingPosition, 0);
    CHECK_EQ(defaults.headingYoff, 0);
    CHECK(defaults.chartText.empty());
    CHECK(defaults.chartTextAlt.empty());
    CHECK_EQ(defaults.chartTextOverlay, std::nullopt);
    for (const char *key : {"heading_position", "heading_yoff", "chart_text", "chart_text_alt",
                            "chart_text_overlay"})
        CHECK(toTomlText(defaults).find(key) == std::string::npos);

    const std::string text = R"(
heading_position = 50
heading_yoff = 3
chart_text = "#112233"
chart_text_alt = "#445566"
chart_text_overlay = true
)";
    Diagnostics diagnostics;
    const Theme parsed = parseThemeText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(parsed.headingPosition, 50);
    CHECK_EQ(parsed.headingYoff, 3);
    CHECK_EQ(parsed.chartText, std::string("#112233"));
    CHECK_EQ(parsed.chartTextAlt, std::string("#445566"));
    CHECK_EQ(parsed.chartTextOverlay, std::optional<bool>(true));

    Diagnostics roundDiagnostics;
    CHECK_EQ(parseThemeText(toTomlText(parsed), &roundDiagnostics, true), parsed);
    CHECK(roundDiagnostics.ok());

    // Values outside the schema are clamped rather than rejected.
    const Theme clamped = parseThemeText("heading_position = 120\nheading_yoff = -4\n");
    CHECK_EQ(clamped.headingPosition, 100);
    CHECK_EQ(clamped.headingYoff, 0);

    for (const char *wrong : {"heading_position = \"half\"", "heading_yoff = true",
                              "chart_text = 1", "chart_text_alt = 2",
                              "chart_text_overlay = \"yes\""}) {
        Diagnostics strict;
        parseThemeText(wrong, &strict, true);
        CHECK(!strict.ok());
        CHECK_EQ(parseThemeText(wrong), defaults);
    }
}

void testThemeSurfaces() {
    const Theme defaults = defaultTheme();
    CHECK(!defaults.surfaces.hasAny());
    CHECK(toTomlText(defaults).find("[surfaces") == std::string::npos);

    const std::string text = R"(
[surfaces.bar]
image = "assets/bar.png"
mode = "tile"
opacity = 0.8
[surfaces.panel]
image = "assets/panel.png"
mode = "nine-slice"
slice = 6
slice_left = 2
slice_right = 7
slice_top = 1
slice_bottom = 3
tint = "#112233"
tint_opacity = 0.2
[surfaces.chart]
image = "assets/chart.png"
mode = "stretch"
[surfaces.grid]
image = "assets/grid.png"
mode = "stretch"
[surfaces.meter_track]
image = "assets/track.png"
[surfaces.meter_indicator]
image = "assets/krell.png"
mode = "stretch"
frames = 32
frame_axis = "vertical"
[surfaces.net_leds]
image = "net/decal_net_leds.png"
mode = "stretch"
frames = 4
frame_axis = "vertical"
[surfaces.frame_top]
image = "assets/top.png"
mode = "tile"
thickness = 4
[surfaces.frame_bottom]
image = "assets/bottom.png"
mode = "stretch"
[surfaces.frame_left]
image = "assets/left.png"
[surfaces.frame_right]
image = "assets/right.png"
[surfaces.top]
image = "assets/banner.png"
mode = "stretch"
height = 18
keep_aspect = true
[surfaces.panel_cpu]
image = "assets/cpu.png"
mode = "tile"
[surfaces.panel_icon_cpu]
image = "assets/cpu-icon.png"
mode = "stretch"
)";
    Diagnostics diagnostics;
    const Theme parsed = parseThemeText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK(parsed.surfaces.bar.has_value());
    CHECK(parsed.surfaces.panel.has_value());
    CHECK(parsed.surfaces.chart.has_value());
    CHECK(parsed.surfaces.grid.has_value());
    CHECK(parsed.surfaces.meterTrack.has_value());
    CHECK(parsed.surfaces.meterIndicator.has_value());
    CHECK(parsed.surfaces.netLeds.has_value());
    CHECK(parsed.surfaces.frameTop.has_value());
    CHECK(parsed.surfaces.frameBottom.has_value());
    CHECK(parsed.surfaces.frameLeft.has_value());
    CHECK(parsed.surfaces.frameRight.has_value());
    CHECK(parsed.surfaces.top.has_value());
    if (parsed.surfaces.top) {
        CHECK_EQ(parsed.surfaces.top->height, 18);
        CHECK(parsed.surfaces.top->keepAspect);
    }
    CHECK(parsed.surfaces.panelByKind.contains("cpu"));
    CHECK(parsed.surfaces.panelIcons.contains("cpu"));
    if (parsed.surfaces.bar) {
        CHECK_EQ(parsed.surfaces.bar->image, std::string("assets/bar.png"));
        CHECK(parsed.surfaces.bar->mode == SurfaceMode::Tile);
        CHECK(std::abs(parsed.surfaces.bar->opacity - 0.8) < 1e-9);
    }
    if (parsed.surfaces.grid) {
        CHECK_EQ(parsed.surfaces.grid->image, std::string("assets/grid.png"));
        CHECK(parsed.surfaces.grid->mode == SurfaceMode::Stretch);
    }
    if (parsed.surfaces.panel) {
        CHECK(parsed.surfaces.panel->mode == SurfaceMode::NineSlice);
        CHECK_EQ(parsed.surfaces.panel->slice, 6);
        CHECK_EQ(parsed.surfaces.panel->sliceLeft, 2);
        CHECK_EQ(parsed.surfaces.panel->sliceRight, 7);
        CHECK_EQ(parsed.surfaces.panel->sliceTop, 1);
        CHECK_EQ(parsed.surfaces.panel->sliceBottom, 3);
        CHECK_EQ(parsed.surfaces.panel->tint, std::string("#112233"));
        CHECK(std::abs(parsed.surfaces.panel->tintOpacity - 0.2) < 1e-9);
    }
    if (parsed.surfaces.meterIndicator) {
        CHECK_EQ(parsed.surfaces.meterIndicator->frames, 32);
        CHECK(parsed.surfaces.meterIndicator->frameAxis == FrameAxis::Vertical);
    }
    if (parsed.surfaces.netLeds) {
        CHECK_EQ(parsed.surfaces.netLeds->image, std::string("net/decal_net_leds.png"));
        CHECK_EQ(parsed.surfaces.netLeds->frames, 4);
        CHECK(parsed.surfaces.netLeds->frameAxis == FrameAxis::Vertical);
    }
    if (parsed.surfaces.frameTop)
        CHECK_EQ(parsed.surfaces.frameTop->thickness, 4);

    Diagnostics roundDiagnostics;
    const Theme roundTripped = parseThemeText(toTomlText(parsed), &roundDiagnostics, true);
    CHECK(roundDiagnostics.ok());
    CHECK_EQ(roundTripped, parsed);
    const std::string serialized = toTomlText(parsed);
    CHECK(serialized.find("[surfaces.bar]") != std::string::npos);
    CHECK(serialized.find("[surfaces.grid]") != std::string::npos);
    CHECK(serialized.find("[surfaces.meter_indicator]") != std::string::npos);
    CHECK(serialized.find("[surfaces.net_leds]") != std::string::npos);
    CHECK(serialized.find("[surfaces.frame_top]") != std::string::npos);
    CHECK(serialized.find("[surfaces.frame_bottom]") != std::string::npos);
    CHECK(serialized.find("[surfaces.top]") != std::string::npos);
    CHECK(serialized.find("[surfaces.panel_cpu]") != std::string::npos);
    CHECK(serialized.find("[surfaces.panel_icon_cpu]") != std::string::npos);
    CHECK(serialized.find("slice_left") != std::string::npos);
    CHECK(serialized.find("slice_right") != std::string::npos);
    CHECK(serialized.find("slice_top") != std::string::npos);
    CHECK(serialized.find("slice_bottom") != std::string::npos);
    CHECK(serialized.find("thickness") != std::string::npos);
    CHECK(serialized.find("frame_axis") != std::string::npos);

    // A surface with only the historical fields still serializes without the
    // new keys, so existing packs stay byte-identical.
    const Theme plainSurface =
        parseThemeText("[surfaces.panel]\nimage = \"a.png\"\n");
    const std::string plainText = toTomlText(plainSurface);
    CHECK(plainText.find("slice_left") == std::string::npos);
    CHECK(plainText.find("slice_right") == std::string::npos);
    CHECK(plainText.find("slice_top") == std::string::npos);
    CHECK(plainText.find("slice_bottom") == std::string::npos);
    CHECK(plainText.find("thickness") == std::string::npos);
    CHECK(plainText.find("frame_axis") == std::string::npos);

    Diagnostics unsafe;
    const Theme rejected =
        parseThemeText("[surfaces.bar]\nimage = \"../outside.png\"\n", &unsafe, true);
    CHECK(!unsafe.ok());
    CHECK(!rejected.surfaces.bar);
    CHECK(!isSafeThemeAssetPath("/etc/passwd"));
    CHECK(!isSafeThemeAssetPath("assets/../../etc/passwd"));
    CHECK(isSafeThemeAssetPath("assets/bar.png"));

    Diagnostics unknownMode;
    parseThemeText("[surfaces.chart]\nimage = \"a.png\"\nmode = \"mirror\"\n", &unknownMode, true);
    CHECK(!unknownMode.ok());
    Diagnostics unknownAxis;
    parseThemeText("[surfaces.chart]\nimage = \"a.png\"\nframe_axis = \"diagonal\"\n",
                   &unknownAxis, true);
    CHECK(!unknownAxis.ok());
}

void testThemeVariantMetadata() {
    const std::string text = R"TOML(
font_family = "Fira"
background = "#000000"
foreground = "#ffffff"
label = "#aaaaaa"
muted = "#888888"
variant_of = "gkrellmdefault"
variant_label = "Warm text"
)TOML";
    Diagnostics diagnostics;
    const Theme parsed = parseThemeText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(parsed.variantOf, std::string("gkrellmdefault"));
    CHECK_EQ(parsed.variantLabel, std::string("Warm text"));
    const toml::table out = toToml(parsed);
    CHECK(out["variant_of"].value<std::string>().value_or("") == "gkrellmdefault");
    CHECK(out["variant_label"].value<std::string>().value_or("") == "Warm text");

    const Theme plain = parseThemeText(R"TOML(
font_family = "Fira"
background = "#000000"
foreground = "#ffffff"
label = "#aaaaaa"
muted = "#888888"
)TOML", &diagnostics, true);
    CHECK(plain.variantOf.empty());
    const toml::table out2 = toToml(plain);
    CHECK(!out2.contains("variant_of"));
    CHECK(!out2.contains("variant_label"));
}

void testThemeDiscovery() {
    namespace fs = std::filesystem;
    std::error_code error;
    const fs::path root = fs::temp_directory_path() / "xerotop-theme-discovery";
    fs::remove_all(root, error);
    const fs::path configRoot = root / "config";
    const fs::path dataRoot = root / "data";
    const fs::path userThemes = configRoot / "xerotop-qt" / "themes";
    const fs::path systemThemes = dataRoot / "xerotop-qt" / "themes";

    const auto writeTheme = [&error](const fs::path &path, std::string_view background) {
        fs::create_directories(path.parent_path(), error);
        std::ofstream out(path, std::ios::trunc);
        out << "background = \"" << background << "\"\n";
    };

    fs::create_directories(userThemes / "userpack");
    writeTheme(userThemes / "userpack" / "theme.toml", "#111111");
    writeTheme(userThemes / "flat.toml", "#222222");
    fs::create_directories(systemThemes / "syspack");
    writeTheme(systemThemes / "syspack" / "theme.toml", "#333333");
    // Same name at both scopes: the user flat file must shadow the system pack.
    fs::create_directories(systemThemes / "flat");
    writeTheme(systemThemes / "flat" / "theme.toml", "#444444");
    writeTheme(userThemes / "huge.toml",
               "#555555"); // replaced with an oversized file below
    {
        std::ofstream out(userThemes / "huge.toml", std::ios::trunc);
        out << "background = \"#555555\"\n#" << std::string(300 * 1024, 'x') << '\n';
    }

    const auto savedConfig = std::getenv("XDG_CONFIG_HOME");
    const auto savedData = std::getenv("XDG_DATA_HOME");
    const auto savedDirs = std::getenv("XDG_DATA_DIRS");
    const std::string oldConfig = savedConfig ? savedConfig : "";
    const std::string oldData = savedData ? savedData : "";
    const std::string oldDirs = savedDirs ? savedDirs : "";
    const bool hadConfig = savedConfig != nullptr;
    const bool hadData = savedData != nullptr;
    const bool hadDirs = savedDirs != nullptr;

    setenv("XDG_CONFIG_HOME", configRoot.c_str(), 1);
    setenv("XDG_DATA_HOME", dataRoot.c_str(), 1);
    setenv("XDG_DATA_DIRS", (root / "empty").c_str(), 1);

    const std::vector<std::string> names = listThemeNames();
    const auto contains = [&names](std::string_view name) {
        return std::find(names.begin(), names.end(), name) != names.end();
    };
    CHECK(contains("flat"));
    CHECK(contains("userpack"));
    CHECK(contains("syspack"));
    CHECK(contains("huge"));

    const Theme userPack = resolveTheme("userpack");
    CHECK_EQ(userPack.background, std::string("#111111"));
    CHECK_EQ(userPack.assetDir,
             (userThemes / "userpack").lexically_normal().string());

    const Theme systemPack = resolveTheme("syspack");
    CHECK_EQ(systemPack.background, std::string("#333333"));
    CHECK_EQ(systemPack.assetDir,
             (systemThemes / "syspack").lexically_normal().string());

    const Theme flat = resolveTheme("flat");
    CHECK_EQ(flat.background, std::string("#222222"));
    CHECK(flat.assetDir.empty());

    // Over the size cap: do not parse, fall back to the built-in default.
    const Theme huge = resolveTheme("huge");
    CHECK_EQ(huge, defaultTheme());

    if (hadConfig)
        setenv("XDG_CONFIG_HOME", oldConfig.c_str(), 1);
    else
        unsetenv("XDG_CONFIG_HOME");
    if (hadData)
        setenv("XDG_DATA_HOME", oldData.c_str(), 1);
    else
        unsetenv("XDG_DATA_HOME");
    if (hadDirs)
        setenv("XDG_DATA_DIRS", oldDirs.c_str(), 1);
    else
        unsetenv("XDG_DATA_DIRS");

    fs::remove_all(root, error);
}

void testPanelKindsAndHeader() {
    const auto &kinds = panelKinds();
    CHECK_EQ(kinds.size(), std::size_t(19));
    for (std::size_t i = 0; i < kinds.size(); ++i) {
        for (std::size_t j = i + 1; j < kinds.size(); ++j)
            CHECK(kinds[i].id != kinds[j].id);
    }
    CHECK(hasGraph("cpu"));
    CHECK(!hasGraph("clock"));
    CHECK(hasLabelToggle("cores"));
    CHECK(!hasLabelToggle("tray"));

    const PanelConfig cpu = defaultPanel("cpu");
    CHECK_EQ(cpu.kind, std::string("cpu"));
    CHECK_EQ(cpu.interval, 1.0);
    CHECK_EQ(cpu.graph, true);
    CHECK_EQ(cpu.showLabel, true);
    CHECK_EQ(cpu.core, -1);
    CHECK_EQ(defaultPanel("not-a-panel").kind, std::string("header"));
    CHECK_EQ(defaultPanelToml("cpu"), std::string("type = \"cpu\""));

    CHECK_EQ(headerGlyphs().size(), std::size_t(20));
    for (std::size_t i = 0; i < headerGlyphs().size(); ++i) {
        CHECK(!headerGlyphs()[i].glyph.empty());
        for (std::size_t j = i + 1; j < headerGlyphs().size(); ++j)
            CHECK(headerGlyphs()[i].name != headerGlyphs()[j].name);
    }
    CHECK_EQ(defaultGlyph("@menu"), std::string("\uF011"));
    CHECK_EQ(defaultGlyph("systemctl reboot"), std::string("\uF021"));
    CHECK_EQ(defaultGlyph("loginctl lock-session"), std::string("\uF023"));
    CHECK_EQ(defaultGlyph(""), std::string());

    Actions actions;
    actions.lock = "my-lock";
    const std::vector<HeaderButton> buttons = defaultHeaderButtons(actions);
    CHECK_EQ(buttons.size(), std::size_t(2));
    CHECK_EQ(buttons[1].slot, HeaderSlot::TimeRight);
    CHECK_EQ(buttons[1].command, std::string("my-lock"));
}

void testSensors() {
    CHECK_EQ(inputKind("temp1"), SensorKind::Temp);
    CHECK_EQ(inputKind("fan2"), SensorKind::Fan);
    CHECK_EQ(inputKind("in0"), SensorKind::Voltage);
    CHECK_EQ(inputKind("power1"), SensorKind::Temp);
    CHECK_EQ(AVG_CHIP, std::string_view("@avg"));
}

void testFastBarConfig() {
    Diagnostics diagnostics;
    const Config config = parseConfigText(
        "[[panel]]\ntype = \"cpu\"\ninterval = 2\nbar_interval = 0.1\nbar_ema_period = 5\n",
        &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.panel.size(), std::size_t(1));
    CHECK(config.panel[0].barInterval.has_value());
    CHECK(std::abs(config.panel[0].barInterval.value_or(0.0) - 0.1) < 1e-9);
    CHECK_EQ(config.panel[0].barEmaPeriod, 5);

    Diagnostics roundTripDiagnostics;
    const Config roundTripped = parseConfigText(toTomlText(config), &roundTripDiagnostics, true);
    CHECK(roundTripDiagnostics.ok());
    CHECK(std::abs(roundTripped.panel[0].barInterval.value_or(0.0) - 0.1) < 1e-9);
    CHECK_EQ(roundTripped.panel[0].barEmaPeriod, 5);

    Diagnostics defaultsDiagnostics;
    const Config defaults = parseConfigText("[[panel]]\ntype = \"cpu\"\n", &defaultsDiagnostics, true);
    CHECK(defaultsDiagnostics.ok());
    CHECK(!defaults.panel[0].barInterval.has_value());
    CHECK(!defaults.panel[0].barEmaPeriod.has_value());
}

void testAlerts() {
    Diagnostics diagnostics;
    Config config = parseConfigText("[[panel]]\ntype = \"cpu\"\n", &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK(evaluateAlert(999.0, config.panel[0]) == AlertLevel::None);

    config.panel[0].warnAbove = 80.0;
    config.panel[0].alarmAbove = 95.0;
    CHECK(evaluateAlert(79.0, config.panel[0]) == AlertLevel::None);
    CHECK(evaluateAlert(80.0, config.panel[0]) == AlertLevel::Warning);
    CHECK(evaluateAlert(94.9, config.panel[0]) == AlertLevel::Warning);
    CHECK(evaluateAlert(95.0, config.panel[0]) == AlertLevel::Alarm);

    config.panel[0].warnBelow = 20.0;
    config.panel[0].alarmBelow = 10.0;
    CHECK(evaluateAlert(20.0, config.panel[0]) == AlertLevel::Warning);
    CHECK(evaluateAlert(10.0, config.panel[0]) == AlertLevel::Alarm);
    // Alarm wins over warning when both sides fire.
    CHECK(evaluateAlert(95.0, config.panel[0]) == AlertLevel::Alarm);
    CHECK(evaluateAlert(10.0, config.panel[0]) == AlertLevel::Alarm);

    Config lowOnly = config;
    lowOnly.panel[0].warnAbove.reset();
    lowOnly.panel[0].alarmAbove.reset();
    CHECK(evaluateAlert(50.0, lowOnly.panel[0]) == AlertLevel::None);
    CHECK(evaluateAlert(21.0, lowOnly.panel[0]) == AlertLevel::None);
    CHECK(evaluateAlert(19.9, lowOnly.panel[0]) == AlertLevel::Warning);
}

void testCompatibilityConfig() {
    Diagnostics diagnostics;
    const Config config = parseConfigText(
        "[bar]\nfollow_theme_charts = true\n"
        "[[panel]]\n"
        "type = \"cpu\"\n"
        "graph_scale = \"krellix\"\n"
        "graph_scale_max = 80\n"
        "graph_fixed_grids = 3\n"
        "cpu_stack = true\n"
        "omit_nice = true\n"
        "text_format = \"$T $u\"\n"
        "warn_above = 80\n"
        "alarm_above = 95\n"
        "warn_below = 10\n"
        "alarm_below = 5\n",
        &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.bar.followThemeCharts, std::optional<bool>(true));
    CHECK_EQ(config.panel.size(), std::size_t(1));
    CHECK(config.panel[0].graphScale == ScaleProfile::Krellix);
    CHECK(std::abs(config.panel[0].graphScaleMax.value_or(0.0) - 80.0) < 1e-9);
    CHECK_EQ(config.panel[0].graphFixedGrids, std::optional<int>(3));
    CHECK_EQ(config.panel[0].cpuStack, std::optional<bool>(true));
    CHECK_EQ(config.panel[0].omitNice, std::optional<bool>(true));
    CHECK_EQ(config.panel[0].textFormat, std::optional<std::string>("$T $u"));
    CHECK(std::abs(config.panel[0].warnAbove.value_or(0.0) - 80.0) < 1e-9);
    CHECK(std::abs(config.panel[0].alarmAbove.value_or(0.0) - 95.0) < 1e-9);
    CHECK(std::abs(config.panel[0].warnBelow.value_or(0.0) - 10.0) < 1e-9);
    CHECK(std::abs(config.panel[0].alarmBelow.value_or(0.0) - 5.0) < 1e-9);

    Diagnostics roundTripDiagnostics;
    const Config roundTripped = parseConfigText(toTomlText(config), &roundTripDiagnostics, true);
    CHECK(roundTripDiagnostics.ok());
    CHECK_EQ(roundTripped, config);

    Diagnostics defaultsDiagnostics;
    const Config defaults = parseConfigText(
        "[bar]\nthickness = 100\n[[panel]]\ntype = \"cpu\"\ninterval = 2\n",
        &defaultsDiagnostics, true);
    CHECK(defaultsDiagnostics.ok());
    CHECK(!defaults.bar.followThemeCharts.has_value());
    CHECK(!defaults.panel[0].graphScale.has_value());
    CHECK(!defaults.panel[0].graphScaleMax.has_value());
    CHECK(!defaults.panel[0].graphFixedGrids.has_value());
    CHECK(!defaults.panel[0].cpuStack.has_value());
    CHECK(!defaults.panel[0].omitNice.has_value());
    CHECK(!defaults.panel[0].textFormat.has_value());
    CHECK(!defaults.panel[0].warnAbove.has_value());
    CHECK(!defaults.panel[0].alarmAbove.has_value());
    CHECK(!defaults.panel[0].warnBelow.has_value());
    CHECK(!defaults.panel[0].alarmBelow.has_value());

    const std::string sparse = toTomlText(defaults);
    const std::string defaultText = toTomlText(defaultConfig());
    for (const char *key : {"follow_theme_charts", "graph_scale", "graph_scale_max",
                             "graph_fixed_grids",
                            "cpu_stack", "omit_nice", "text_format", "warn_above",
                            "alarm_above", "warn_below", "alarm_below"}) {
        CHECK(sparse.find(key) == std::string::npos);
        CHECK(defaultText.find(key) == std::string::npos);
    }

    Diagnostics explicitOffDiagnostics;
    const Config explicitOff = parseConfigText(
        "[bar]\nfollow_theme_charts = false\n[[panel]]\ntype = \"cpu\"\ncpu_stack = false\n",
        &explicitOffDiagnostics, true);
    CHECK(explicitOffDiagnostics.ok());
    const std::string offText = toTomlText(explicitOff);
    CHECK(offText.find("follow_theme_charts") != std::string::npos);
    CHECK(offText.find("cpu_stack") != std::string::npos);

    Diagnostics invalidDiagnostics;
    parseConfigText("[[panel]]\ntype = \"cpu\"\ngraph_scale = \"other\"\n",
                    &invalidDiagnostics, true);
    CHECK(!invalidDiagnostics.ok());
    CHECK(!parseConfigText("[[panel]]\ntype = \"cpu\"\ngraph_scale = \"other\"\n")
               .panel[0]
               .graphScale.has_value());

    for (const char *badValue : {"-1", "6", "\"3\""}) {
        Diagnostics badDiagnostics;
        const Config bad = parseConfigText(
            std::string("[[panel]]\ntype = \"cpu\"\ngraph_fixed_grids = ") + badValue + "\n",
            &badDiagnostics, true);
        CHECK(!badDiagnostics.ok());
        CHECK(!bad.panel[0].graphFixedGrids.has_value());
    }
    Diagnostics zeroDiagnostics;
    const Config zero = parseConfigText(
        "[[panel]]\ntype = \"cpu\"\ngraph_fixed_grids = 0\n", &zeroDiagnostics, true);
    CHECK(zeroDiagnostics.ok());
    CHECK_EQ(zero.panel[0].graphFixedGrids, std::optional<int>(0));
    CHECK(toTomlText(zero).find("graph_fixed_grids") == std::string::npos);
}

void testTierClassification() {
    const Config base = defaultConfig();
    const Theme baseTheme = defaultTheme();

    CHECK(needs(base, baseTheme, base, baseTheme).empty());

    const auto classify = [&](auto mutate) {
        Config changed = base;
        Theme theme = baseTheme;
        mutate(changed, theme);
        return needs(base, baseTheme, changed, theme);
    };

    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.opacity = 0.4; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.cornerRadius = 8; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.cornerMode = CornerMode::EdgeAware; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.thickness += 1; }),
             (Needs{.relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.floating = true; }),
             (Needs{.relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.x += 10; }),
             (Needs{.relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.y += 10; }),
             (Needs{.relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.length = BarLength::pixels(600); }),
             (Needs{.restyle = true, .relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.align = Align::End; }),
             (Needs{.restyle = true, .relayout = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.edge = Edge::Top; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.reverse = !c.bar.reverse; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.graphGamma += 0.5; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.meterThickness += 1; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.smooth = !c.bar.smooth; }),
             (Needs{.smooth = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.smoothBattery = !c.bar.smoothBattery; }),
             (Needs{.smooth = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.mail.command += " --new"; }),
             (Needs{.mail = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.graphDefaults.graphHeight = 36; }),
             (Needs{.full = true}));

    // Phase 5: cpu_stack changes series count -> full rebuild. omit_nice is a
    // light in-place option only when cpu_stack is active.
    {
        Config cpu = base;
        PanelConfig pc;
        pc.kind = "cpu";
        pc.interval = 1.0;
        pc.graph = true;
        cpu.panel = {pc};
        CHECK_EQ(needs(cpu, baseTheme, cpu, baseTheme), (Needs{}));

        Config stacked = cpu;
        stacked.panel[0].cpuStack = true;
        const Needs stackNeeds = needs(cpu, baseTheme, stacked, baseTheme);
        CHECK(stackNeeds.full);

        Config stackedOmit = stacked;
        stackedOmit.panel[0].omitNice = true;
        const Needs omitNeeds = needs(stacked, baseTheme, stackedOmit, baseTheme);
        CHECK(omitNeeds.restyle);
        CHECK(!omitNeeds.full);

        // omit_nice while cpu_stack is off has no runtime effect; it must not
        // force a rebuild or restyle.
        Config offOmit = cpu;
        offOmit.panel[0].omitNice = true;
        const Needs offNeeds = needs(cpu, baseTheme, offOmit, baseTheme);
        CHECK(offNeeds.empty());
    }
    CHECK_EQ(classify([](Config &c, Theme &) { c.power.batteryIntervalMultiplier += 0.5; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.themeSwitch.autoSwitch = true; }),
             (Needs{.themeSync = true}));
    CHECK_EQ(classify([](Config &, Theme &t) { t.background = "#123456"; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &, Theme &t) { t.metrics.chartHeight = 30; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &, Theme &t) {
                 t.chartTextCorner = OverlayTextCorner::TopRight;
             }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &, Theme &t) {
                 t.surfaces.chart =
                     ThemeSurface{.image = "assets/chart.png", .mode = SurfaceMode::Tile};
             }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &, Theme &t) { t.fontFamily = "Other"; }),
             (Needs{.restyle = true}));
    // Graph series colors can be swapped in place, so a theme switch that only
    // changes the palette keeps graph history.
    CHECK_EQ(classify([](Config &, Theme &t) { t.cyan = "#000000"; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &, Theme &t) { t.header = std::vector<HeaderButton>{}; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.theme = "nyz"; }), Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[0].interval += 1.0; }),
             (Needs{.panelIntervals = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[0].interval += 1.0;
                 c.panel[0].overlayText = true;
             }),
             (Needs{.restyle = true, .panelIntervals = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[0].overlayTextCorner = OverlayTextCorner::BottomCenter;
             }),
             (Needs{.restyle = true}));
    // Optional CPU bar cadence/EMA retune in place, preserving graph history.
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].barInterval = 0.1; }),
             (Needs{.barCadence = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].barEmaPeriod = 5; }),
             (Needs{.barCadence = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[1].barInterval = 0.1;
                 c.panel[0].overlayText = true;
             }),
             (Needs{.restyle = true, .barCadence = true}));

    // Opt-in compatibility keys use the lightest tier that can affect them.
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.followThemeCharts = true; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[1].graphScale = ScaleProfile::Gkrellm;
             }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].graphScaleMax = 80.0; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].graphFixedGrids = 3; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].omitNice = true; }), Needs{});
    {
        Config stacked = base;
        stacked.panel[1].cpuStack = true;
        Config noNice = stacked;
        noNice.panel[1].omitNice = true;
        CHECK_EQ(needs(stacked, baseTheme, noNice, baseTheme), (Needs{.restyle = true}));
    }
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].textFormat = "$T"; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].warnAbove = 80.0; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[1].graphScale = ScaleProfile::Krellix;
                 c.panel[1].barInterval = 0.1;
             }),
             (Needs{.restyle = true, .barCadence = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].cpuStack = true; }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &, Theme &t) {
                 t.graph.scaleProfile = ScaleProfile::Krellix;
             }),
             (Needs{.restyle = true}));
    // Materialized defaults are data, not behavior changes.
    CHECK_EQ(classify([](Config &c, Theme &) { c.bar.followThemeCharts = false; }), Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[1].graphScale = ScaleProfile::Current;
             }),
             Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].graphScaleMax = 0.0; }), Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].graphFixedGrids = 0; }), Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].cpuStack = false; }), Needs{});
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[1].omitNice = false; }), Needs{});
    {
        Config withFollow = base;
        withFollow.bar.followThemeCharts = true;
        Config explicitCurrent = withFollow;
        explicitCurrent.panel[1].graphScale = ScaleProfile::Current;
        CHECK_EQ(needs(withFollow, baseTheme, explicitCurrent, baseTheme),
                 (Needs{.restyle = true}));
    }
    // Moving secondary text in or out of the graph is applied in place.
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[0].overlayText = true; }),
             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.panel[3].netLeds = NetLedMode::Dots; }),

             (Needs{.restyle = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.panel[0].overlayText = true;
                 c.panel[0].graph = false;
             }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) {
                 c.temp.sensors.push_back(TempSensor{"k10temp", "temp1", "", "", 0.0});
             }),
             (Needs{.full = true}));
    CHECK_EQ(classify([](Config &c, Theme &) { c.weather.location += "x"; }),
             (Needs{.full = true}));

    {
        Config withHeader = base;
        withHeader.header = std::vector<HeaderButton>{
            HeaderButton{HeaderSlot::TimeLeft, "I", "lock", ""},
        };
        Config changed = withHeader;
        changed.header[0].command = "loginctl lock-session";
        CHECK_EQ(needs(withHeader, baseTheme, changed, baseTheme), (Needs{.header = true}));
        changed = withHeader;
        changed.header[0].icon = "J";
        CHECK_EQ(needs(withHeader, baseTheme, changed, baseTheme), (Needs{.full = true}));
    }

    {
        Config config = base;
        Theme theme = baseTheme;
        const auto [next, classification] = selectTheme(config, theme, "gkrellm");
        CHECK_EQ(config.theme, std::string("gkrellm"));
        CHECK_EQ(next, resolveTheme("gkrellm"));
        // A bundled preset changes palette colors but no panel structure, so the
        // switch restyles in place and keeps graph history.
        CHECK(classification.restyle);
        CHECK(!classification.full);
    }
}

void testMergeText() {
    const std::string original =
        "# top comment\n"
        "theme = \"breeze\" # which theme\n"
        "\n"
        "[bar]\n"
        "edge = \"top\" # edge comment\n"
        "thickness = 60\n"
        "\n"
        "[[panel]]\n"
        "type = \"cpu\"\n"
        "interval = 1.0\n"
        "\n"
        "[[panel]]\n"
        "type = \"tray\"\n";

    toml::table edited = toml::parse(original, "merged.toml");
    edited.insert_or_assign("theme", "nyz");
    edited.insert_or_assign("new_section", toml::table{{"value", 7}});
    auto *bar = edited["bar"].as_table();
    bar->insert_or_assign("edge", "left");
    bar->insert_or_assign("opacity", 0.5);

    const std::string merged = mergeConfigText(original, toTomlText(edited));
    CHECK(merged.find("# top comment") != std::string::npos);
    CHECK(merged.find("# which theme") != std::string::npos);
    CHECK(merged.find("# edge comment") != std::string::npos);
    CHECK(merged.find("theme = 'nyz'") != std::string::npos);
    CHECK(merged.find("edge = 'left'") != std::string::npos);
    CHECK(merged.find("opacity = 0.5") != std::string::npos);
    CHECK(merged.find("[new_section]") != std::string::npos);

    Diagnostics diagnostics;
    const Config reparsed = parseConfigText(merged, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(reparsed.theme, std::string("nyz"));
    CHECK_EQ(reparsed.bar.edge, Edge::Left);
    CHECK_EQ(reparsed.bar.thickness, 60);
    CHECK_EQ(reparsed.bar.opacity, 0.5);
    CHECK_EQ(reparsed.panel.size(), std::size_t(2));

    // Adding a key to a panel rewrites the whole block array. The replacement
    // must cover the final panel's body too, or its keys are left behind and
    // the merged document fails to parse with a duplicate `type`.
    toml::table panelEdit = toml::parse(original, "merged.toml");
    auto *lastPanel = panelEdit["panel"].as_array()->at(1).as_table();
    lastPanel->insert_or_assign("interval", 2.0);
    lastPanel->insert_or_assign("show_icon", false);
    const std::string panelMerged = mergeConfigText(original, toTomlText(panelEdit));
    Diagnostics panelDiagnostics;
    const Config panelConfig = parseConfigText(panelMerged, &panelDiagnostics, true);
    CHECK(panelDiagnostics.ok());
    CHECK_EQ(panelConfig.panel.size(), std::size_t(2));
    CHECK_EQ(panelConfig.panel[1].interval, 2.0);
    CHECK(panelConfig.panel[1].showIcon == std::optional<bool>(false));

    // A document whose original text cannot be parsed falls back to the edited
    // text instead of failing the save.
    CHECK_EQ(mergeConfigText("not = [valid", "theme = \"default\"\n"),
             std::string("theme = \"default\"\n"));
}

void testPathsAndImport() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "xerotop-qt-common-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root / "xerotop" / "themes", error);
    {
        std::ofstream config(root / "xerotop" / "config.toml");
        config << "theme = \"gkrellm\"\n";
        std::ofstream theme(root / "xerotop" / "themes" / "mine.toml");
        theme << defaultConfigToml();
    }

    const std::string oldXdg = std::getenv("XDG_CONFIG_HOME") ? std::getenv("XDG_CONFIG_HOME") : "";
    setenv("XDG_CONFIG_HOME", root.c_str(), 1);

    CHECK_EQ(configDir(), root / "xerotop-qt");
    CHECK_EQ(configPath(), root / "xerotop-qt" / "config.toml");
    CHECK_EQ(backupPath(), root / "xerotop-qt" / "config.toml.bak");
    CHECK_EQ(themesDir(), root / "xerotop-qt" / "themes");

    CHECK(importLegacyConfig());
    CHECK(std::filesystem::exists(root / "xerotop-qt" / "config.toml"));
    CHECK(std::filesystem::exists(root / "xerotop-qt" / "themes" / "mine.toml"));
    CHECK(!importLegacyConfig());

    if (oldXdg.empty())
        unsetenv("XDG_CONFIG_HOME");
    else
        setenv("XDG_CONFIG_HOME", oldXdg.c_str(), 1);
    std::filesystem::remove_all(root, error);
}

void testLoadWritesStarter() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "xerotop-qt-load-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);

    const std::string oldXdg = std::getenv("XDG_CONFIG_HOME") ? std::getenv("XDG_CONFIG_HOME") : "";
    setenv("XDG_CONFIG_HOME", root.c_str(), 1);

    Diagnostics diagnostics;
    const Config config = loadConfig(&diagnostics);
    CHECK(diagnostics.ok());
    CHECK(std::filesystem::exists(configPath()));
    CHECK_EQ(panelInterval(config, "top"), 3.0);

    // A corrupt document is backed up and salvaged without losing panels.
    {
        std::ofstream out(configPath(), std::ios::trunc);
        out << "[bar]\nthickness = \"huge\"\n[[panel]]\ntype = \"cpu\"\n";
    }
    Diagnostics salvageDiagnostics;
    const Config salvaged = loadConfig(&salvageDiagnostics);
    CHECK(!salvageDiagnostics.ok());
    CHECK_EQ(salvaged.panel.size(), std::size_t(1));
    CHECK_EQ(salvaged.bar.thickness, 150);
    CHECK(std::filesystem::exists(backupPath()));

    // Saving rejects a strictly invalid document and does not touch the file.
    const SaveResult rejected = saveConfigText("[bar]\nthickness = \"huge\"\n");
    CHECK(!rejected.ok);
    CHECK(!rejected.error.empty());
    const SaveResult saved = saveConfigText("theme = \"nyz\"\n");
    CHECK(saved.ok);
    CHECK_EQ(saved.path, configPath());

    if (oldXdg.empty())
        unsetenv("XDG_CONFIG_HOME");
    else
        setenv("XDG_CONFIG_HOME", oldXdg.c_str(), 1);
    std::filesystem::remove_all(root, error);
}

void testSaveBarPlacement() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "xerotop-qt-placement-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);

    const std::string oldXdg =
        std::getenv("XDG_CONFIG_HOME") ? std::getenv("XDG_CONFIG_HOME") : "";
    setenv("XDG_CONFIG_HOME", root.c_str(), 1);
    std::filesystem::create_directories(root / "xerotop-qt");

    const std::string original =
        "# keep this comment\ntheme = \"nyz\"\n\n[bar]\nedge = \"top\"\n";
    CHECK(saveConfigText(original).ok);

    const SaveResult placed = saveBarPlacement(true, 120, 64);
    CHECK(placed.ok);

    std::ifstream input(configPath(), std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string text = buffer.str();
    CHECK(text.find("# keep this comment") != std::string::npos);
    CHECK(text.find("theme = \"nyz\"") != std::string::npos);

    Diagnostics diagnostics;
    const Config config = parseConfigText(text, &diagnostics, true);
    CHECK(diagnostics.ok());
    CHECK_EQ(config.bar.floating, true);
    CHECK_EQ(config.bar.x, 120);
    CHECK_EQ(config.bar.y, 64);
    CHECK_EQ(config.bar.edge, Edge::Top);

    CHECK(saveBarPlacement(false, 120, 64).ok);
    std::ifstream dockedInput(configPath(), std::ios::binary);
    std::ostringstream dockedBuffer;
    dockedBuffer << dockedInput.rdbuf();
    Diagnostics dockedDiagnostics;
    const Config docked = parseConfigText(dockedBuffer.str(), &dockedDiagnostics, true);
    CHECK(dockedDiagnostics.ok());
    CHECK_EQ(docked.bar.floating, false);
    CHECK_EQ(docked.bar.x, 120);
    CHECK_EQ(docked.bar.y, 64);

    if (oldXdg.empty())
        unsetenv("XDG_CONFIG_HOME");
    else
        setenv("XDG_CONFIG_HOME", oldXdg.c_str(), 1);
    std::filesystem::remove_all(root, error);
}

} // namespace

double nearTo(double a, double b) { return std::fabs(a - b) < 1e-6; }

PanelConfig chartPanel(std::string_view kind) {
    PanelConfig panel;
    panel.kind = std::string(kind);
    return panel;
}

void testChartScaleResolution() {
    CHECK(chartKindFor("cpu") == ChartKind::Percent);
    CHECK(chartKindFor("memory") == ChartKind::Percent);
    CHECK(chartKindFor("gpu") == ChartKind::Percent);
    CHECK(chartKindFor("net") == ChartKind::Net);
    CHECK(chartKindFor("disk") == ChartKind::Disk);
    CHECK(chartKindFor("sensors") == ChartKind::None);
    CHECK(chartKindFor("weather") == ChartKind::None);

    // Unset configuration never leaves the historical scaling.
    BarConfig bar;
    Theme theme;
    for (std::string_view kind : {"cpu", "memory", "gpu", "net", "disk", "sensors"})
        CHECK(resolveChartScale(chartPanel(kind), bar, theme) == ChartScale{});

    // A panel override applies on its own and picks the per-kind rule.
    PanelConfig cpu = chartPanel("cpu");
    PanelConfig net = chartPanel("net");
    PanelConfig disk = chartPanel("disk");
    PanelConfig sensors = chartPanel("sensors");
    for (PanelConfig *panel : {&cpu, &net, &disk, &sensors})
        panel->graphScale = ScaleProfile::Gkrellm;
    CHECK(resolveChartScale(cpu, bar, theme).mode == ChartScaleMode::Fixed);
    CHECK(resolveChartScale(net, bar, theme).mode == ChartScaleMode::GridSnap);
    CHECK(resolveChartScale(disk, bar, theme).mode == ChartScaleMode::GridSnap);
    CHECK(resolveChartScale(sensors, bar, theme).mode == ChartScaleMode::Legacy);
    for (PanelConfig *panel : {&cpu, &net, &disk, &sensors})
        panel->graphScale = ScaleProfile::Krellix;
    CHECK(resolveChartScale(cpu, bar, theme).mode == ChartScaleMode::Fixed);
    CHECK(resolveChartScale(net, bar, theme).mode == ChartScaleMode::AdaptivePeak);
    CHECK(resolveChartScale(disk, bar, theme).mode == ChartScaleMode::AdaptivePeak);
    CHECK(resolveChartScale(sensors, bar, theme).mode == ChartScaleMode::Legacy);

    // The theme's profile is data until follow_theme_charts is on.
    PanelConfig plain = chartPanel("net");
    theme.graph.scaleProfile = ScaleProfile::Gkrellm;
    CHECK(resolveChartScale(plain, bar, theme) == ChartScale{});
    bar.followThemeCharts = false;
    CHECK(resolveChartScale(plain, bar, theme) == ChartScale{});
    bar.followThemeCharts = true;
    CHECK(resolveChartScale(plain, bar, theme).mode == ChartScaleMode::GridSnap);
    CHECK(effectiveScaleProfile(plain, bar, theme) == ScaleProfile::Gkrellm);

    // `current` on a panel beats the theme; another profile beats it too.
    plain.graphScale = ScaleProfile::Current;
    CHECK(resolveChartScale(plain, bar, theme) == ChartScale{});
    plain.graphScale = ScaleProfile::Krellix;
    CHECK(resolveChartScale(plain, bar, theme).mode == ChartScaleMode::AdaptivePeak);

    // A theme without a profile stays inert even when following.
    Theme flat;
    PanelConfig other = chartPanel("cpu");
    CHECK(resolveChartScale(other, bar, flat) == ChartScale{});

    // The ceiling only exists when a profile is active.
    PanelConfig capped = chartPanel("cpu");
    capped.graphScaleMax = 50.0;
    BarConfig off;
    CHECK(resolveChartScale(capped, off, flat) == ChartScale{});
    capped.graphScale = ScaleProfile::Gkrellm;
    CHECK(nearTo(resolveChartScale(capped, off, flat).ceiling, 50.0));
    capped.graphScale = ScaleProfile::Current;
    CHECK(resolveChartScale(capped, off, flat) == ChartScale{});
    capped.graphScale = ScaleProfile::Gkrellm;
    capped.graphScaleMax = 0.0;
    CHECK(nearTo(resolveChartScale(capped, off, flat).ceiling, 0.0));

    PanelConfig grids = chartPanel("net");
    grids.graphFixedGrids = 4;
    CHECK(resolveChartScale(grids, off, flat) == ChartScale{});
    grids.graphScale = ScaleProfile::Current;
    CHECK(resolveChartScale(grids, off, flat) == ChartScale{});
    grids.graphScale = ScaleProfile::Gkrellm;
    CHECK_EQ(resolveChartScale(grids, off, flat).fixedGrids, 4);
    grids.graphFixedGrids = 0;
    CHECK_EQ(resolveChartScale(grids, off, flat).fixedGrids, 0);
}

void testGridScaleSequence() {
    // Default GKrellM table is 1-2-3-5-7 with 1.5 per decade.
    CHECK(nearTo(gridSequence(600, false, 5, 5e8, false), 500));
    CHECK(nearTo(gridSequence(140, false, 5, 5e8, false), 100));
    CHECK(nearTo(gridSequence(140, false, 5, 5e8, true), 150));
    CHECK(nearTo(gridSequence(4, false, 1, 5e8, false), 3));
    CHECK(nearTo(gridSequence(26000, false, 5, 5e8, false), 20000));
    CHECK(nearTo(gridSequence(3, false, 5, 5e8, false), 5));       // clamped to low
    CHECK(nearTo(gridSequence(9e9, false, 5, 5e8, true), 5e8));    // clamped to high
    CHECK(nearTo(gridSequence(400, true, 1, 5e8, false), 200));    // 1-2-5 table
    CHECK(nearTo(gridSequence(400, true, 1, 5e8, true), 500));
}

void testGridScaleState() {
    const GridScaleConfig net = gridScaleConfigFor(ChartKind::Net);
    GridScaleState state;

    // Idle chart keeps the monitor's default resolution.
    GridScaleResult r = updateGridScale(state, 0.0, net);
    CHECK(nearTo(r.res, 20000));
    CHECK(nearTo(r.max, 20000));

    // First traffic: base = peak / 5, snapped down; scale max is a multiple.
    r = updateGridScale(state, 3000.0, net);
    CHECK(nearTo(r.res, 500));
    CHECK(nearTo(r.max, 3000));
    r = updateGridScale(state, 3100.0, net);
    CHECK(nearTo(r.res, 500));
    CHECK(nearTo(r.max, 3500));

    // A burst grows the grid immediately.
    r = updateGridScale(state, 130000.0, net);
    CHECK(nearTo(r.res, 20000));
    CHECK(nearTo(r.max, 140000));

    // Traffic collapses: the grid is sticky for nine draws, then recalibrates.
    r = updateGridScale(state, 3000.0, net);
    CHECK(nearTo(r.res, 20000));
    for (int i = 1; i <= 9; ++i) {
        r = updateGridScale(state, 3000.0, net);
        CHECK(nearTo(r.res, 20000));
    }
    r = updateGridScale(state, 3000.0, net);
    CHECK(nearTo(r.res, 500));
    CHECK(nearTo(r.max, 3000));

    // "Stick" mode never recalibrates downward.
    GridScaleConfig stuck = net;
    stuck.stick = true;
    GridScaleState sticky;
    updateGridScale(sticky, 130000.0, stuck);
    for (int i = 0; i < 40; ++i)
        r = updateGridScale(sticky, 10.0, stuck);
    CHECK(nearTo(r.res, 20000));

    // Disk has its own defaults and limits.
    const GridScaleConfig disk = gridScaleConfigFor(ChartKind::Disk);
    CHECK(nearTo(disk.initialRes, 2000));
    CHECK(nearTo(disk.minRes, 10));
    GridScaleState diskState;
    CHECK(nearTo(updateGridScale(diskState, 0.0, disk).max, 2000));

    // Net/disk graphs carry KiB/s; the scale works in bytes.
    CHECK(nearTo(chartUnitFor(ChartKind::Net), 1024.0));
    CHECK(nearTo(chartUnitFor(ChartKind::Disk), 1024.0));
    CHECK(nearTo(chartUnitFor(ChartKind::Percent), 1.0));

    // Fixed grids: resolution is round_up(maxval / N) and the top is N grids.
    GridScaleConfig fixed = net;
    fixed.fixedGrids = 2;
    GridScaleState fixedState;
    r = updateGridScale(fixedState, 0.0, fixed);
    CHECK(nearTo(r.res, 20000));
    CHECK(nearTo(r.max, 40000));
    r = updateGridScale(fixedState, 130000.0, fixed);
    CHECK(nearTo(r.res, 70000));
    CHECK(nearTo(r.max, 140000));
    // The first low draw clamps to the 5-grid base and recalibrates to it;
    // later low draws wait the usual ten draws before dropping further.
    r = updateGridScale(fixedState, 3000.0, fixed);
    CHECK(nearTo(r.res, 15000));
    CHECK(nearTo(r.max, 30000));
    for (int i = 0; i < 9; ++i) {
        r = updateGridScale(fixedState, 3000.0, fixed);
        CHECK(nearTo(r.res, 15000));
        CHECK(nearTo(r.max, 30000));
    }
    r = updateGridScale(fixedState, 3000.0, fixed);
    CHECK(nearTo(r.res, 1500));
    CHECK(nearTo(r.max, 3000));

    GridScaleConfig fixedSticky = fixed;
    fixedSticky.stick = true;
    GridScaleState stickyFixed;
    updateGridScale(stickyFixed, 130000.0, fixedSticky);
    for (int i = 0; i < 40; ++i)
        r = updateGridScale(stickyFixed, 10.0, fixedSticky);
    CHECK(nearTo(r.res, 70000));
    CHECK(nearTo(r.max, 140000));
}

void testAdaptivePeak() {
    AdaptivePeakState state;
    CHECK(nearTo(updateAdaptivePeak(state, 0.0), kAdaptiveFloorBytes));
    CHECK(nearTo(updateAdaptivePeak(state, 100000.0), 110000.0));
    CHECK(nearTo(updateAdaptivePeak(state, 0.0), 108900.0));
    CHECK(nearTo(updateAdaptivePeak(state, 50000.0), 107811.0));
    // Decay never drops below the 1 KB/s floor.
    for (int i = 0; i < 2000; ++i)
        updateAdaptivePeak(state, 0.0);
    CHECK(nearTo(state.max, kAdaptiveFloorBytes));
    // The ceiling follows a larger sample immediately.
    CHECK(nearTo(updateAdaptivePeak(state, 2000.0), 2200.0));
}

void testTextFormat() {
    TextFormatValues v;
    v.percent = 42.4;
    v.userPercent = 10.0;
    v.sysPercent = 5.0;
    v.nicePercent = 1.0;
    v.label = "CPU0";
    v.host = "box";
    auto r = formatPanelText("$L $T u=$u s=$s n=$n @$H", v, "cpu");
    CHECK_EQ(r.text, std::string("CPU0 42% u=10% s=5% n=1% @box"));
    CHECK(r.unknownTokens.empty());

    TextFormatValues net;
    net.rxBytesPerSec = 2048.0;
    net.txBytesPerSec = 1024.0;
    net.label = "NET";
    auto n = formatPanelText("$L $r/$t $T $$", net, "net");
    CHECK_EQ(n.text, std::string("NET 2.0K/1.0K 3.0K $"));
    CHECK(n.unknownTokens.empty());

    auto bad = formatPanelText("x $Q $T", v, "cpu");
    CHECK_EQ(bad.text, std::string("x $Q 42%"));
    CHECK_EQ(bad.unknownTokens.size(), std::size_t(1));
    CHECK_EQ(bad.unknownTokens[0], std::string("$Q"));

    TextFormatValues up;
    up.uptimeSeconds = 90061;
    up.load1 = 1.0;
    up.load5 = 2.0;
    up.load15 = 3.5;
    auto u = formatPanelText("$T $1 $5 $15", up, "uptime");
    CHECK_EQ(u.text, std::string("1d 1h 1.00 2.00 3.50"));

    CHECK(!maybeFormatPanelText(std::optional<std::string>{}, v, "cpu").has_value());
    CHECK(!maybeFormatPanelText(std::optional<std::string>{""}, v, "cpu").has_value());

    auto unknown = unknownTextFormatTokens("$T $X $Y $X", "cpu");
    CHECK_EQ(unknown.size(), std::size_t(2));
}

int main() {
    testDefaults();
    testStarterDocument();
    testGlobalGraphDefaults();
    testFloatingBarConfig();
    testTolerantParsing();
    testUptimeIconOption();
    testPanelTextOverlay();
    testOverlayTextCorner();
    testNetLedModeConfig();
    testFastBarConfig();
    testAlerts();
    testCompatibilityConfig();
    testStrictAndLenientFailures();
    testEnumAndLengthParsing();
    testThemes();
    testThemeMetrics();
    testThemeAccents();
    testThemeTextLayout();
    testThemeSurfaces();
    testThemeVariantMetadata();
    testThemeDiscovery();
    testPanelKindsAndHeader();
    testSensors();
    testTierClassification();
    testChartScaleResolution();
    testGridScaleSequence();
    testGridScaleState();
    testAdaptivePeak();
    testTextFormat();
    testMergeText();
    testPathsAndImport();
    testLoadWritesStarter();
    testSaveBarPlacement();

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all common checks passed\n";
    return 0;
}
