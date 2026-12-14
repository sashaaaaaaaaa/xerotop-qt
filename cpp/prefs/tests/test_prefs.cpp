// Exercises the in-process prefs window against a real BarController: live
// applies, theme edits and the comment-preserving save path.

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QImage>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>

#include "bar_controller.h"
#include "bridge.h"
#include "config.h"
#include "gkrellm_import.h"
#include "pages/general.h"
#include "pages/theme.h"
#include "prefs_window.h"
#include "slider_row.h"
#include "theme.h"
#include "theme_import.h"
#include "widgets.h"

namespace {

using namespace xerotop;

int g_failures = 0;

#define CHECK(condition)                                                                          \
    do {                                                                                         \
        if (!(condition)) {                                                                      \
            std::cerr << __FILE__ << ':' << __LINE__ << ": check failed: " #condition << '\n';  \
            ++g_failures;                                                                        \
        }                                                                                        \
    } while (false)

#define CHECK_EQ(a, b)                                                                            \
    do {                                                                                         \
        const auto &_a = (a);                                                                    \
        const auto &_b = (b);                                                                    \
        if (!(_a == _b)) {                                                                       \
            std::cerr << __FILE__ << ':' << __LINE__                                             \
                      << ": check failed: " #a " == " #b << '\n';                               \
            ++g_failures;                                                                        \
        }                                                                                        \
    } while (false)

std::string readFile(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
}

} // namespace

int main(int argc, char **argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");

    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "xerotop-qt-prefs-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    std::filesystem::create_directories(root, error);
    setenv("XDG_CONFIG_HOME", root.c_str(), 1);

    QApplication app(argc, argv);

    Diagnostics diagnostics;
    Config config = loadConfig(&diagnostics);
    CHECK(diagnostics.ok());
    const Theme theme = resolveTheme(config.theme);

    BarController controller(config, theme);
    PrefsWindow window(&controller);

    // A field edit goes straight to the in-process controller.
    window.doc().setDouble("bar.opacity", 0.5);
    window.markDirty(QStringLiteral("bar.opacity"));
    window.applyNow();
    CHECK_EQ(controller.revision(), std::uint64_t(1));
    CHECK(controller.config().bar.opacity == 0.5);
    CHECK(!window.isDirty(QStringLiteral("bar.opacity")));

    // Theme edits travel through the same apply path.
    window.themeDoc().setString("green", QStringLiteral("#00ff11"));
    window.themeEdited();
    window.applyNow();
    CHECK_EQ(controller.revision(), std::uint64_t(2));
    CHECK_EQ(controller.theme().green, std::string("#00ff11"));

    // Save merges into the original document, keeping the starter comments.
    window.doc().setInt("bar.thickness", 42);
    window.markDirty(QStringLiteral("bar.thickness"));
    window.save();

    const std::string saved = readFile(configPath());
    CHECK(saved.find("# xerotop-qt") != std::string::npos);
    CHECK(saved.find("thickness = 42") != std::string::npos);
    CHECK(std::filesystem::exists(backupPath()));

    // A stale base revision is rejected rather than applied out of order.
    controller.switchTheme("nyz");
    const std::uint64_t revision = controller.revision();
    Config stale = controller.config();
    stale.bar.thickness = 99;
    const ApplyResult rejected = controller.apply(stale, controller.theme(), revision - 1);
    CHECK(!rejected.ok);
    CHECK(rejected.error.find("stale") != std::string::npos);
    CHECK_EQ(controller.revision(), revision);

    // ---- theme packs ------------------------------------------------------
    const std::filesystem::path pack = themesDir() / "testpack";
    std::filesystem::create_directories(pack / "assets", error);
    {
        std::ofstream image(pack / "assets" / "panel.png", std::ios::binary | std::ios::trunc);
        image << "not decoded by the save path";
    }
    for (const char *asset : {"frame.png", "banner.png", "cpu.png", "icon.png"}) {
        std::ofstream image(pack / "assets" / asset, std::ios::binary | std::ios::trunc);
        image << "asset " << asset;
    }
    {
        std::ofstream out(pack / "theme.toml", std::ios::trunc);
        out << "background = \"#101014\"\n"
               "green = \"#00ff00\"\n"
               "[surfaces.panel]\n"
               "image = \"assets/panel.png\"\n"
               "mode = \"nine-slice\"\n"
               "slice = 4\n"
               "[surfaces.panel_cpu]\n"
               "image = \"assets/cpu.png\"\n"
               "[surfaces.panel_icon_cpu]\n"
               "image = \"assets/icon.png\"\n"
               "mode = \"stretch\"\n"
               "[surfaces.frame_top]\n"
               "image = \"assets/frame.png\"\n"
               "mode = \"tile\"\n"
               "[surfaces.top]\n"
               "image = \"assets/banner.png\"\n"
               "mode = \"stretch\"\n"
               "height = 8\n";
    }

    CHECK(themeHasSurfaces("testpack"));
    CHECK(!themeHasSurfaces("nyz"));
    const Theme packTheme = resolveTheme("testpack");
    CHECK(packTheme.surfaces.panel.has_value());
    CHECK_EQ(packTheme.assetDir, pack.lexically_normal().string());

    const std::string packToml = resolveThemeToml("testpack");
    CHECK(packToml.find("[surfaces.panel]") != std::string::npos);
    const ThemeSelection selection = selectThemeBundle("testpack");
    CHECK(selection.themeToml.find("[surfaces.panel]") != std::string::npos);
    CHECK(selection.patchToml.find("testpack") != std::string::npos);

    // Selecting a pack through prefs keeps its asset directory on the live
    // theme (the directory is not serialized in theme.toml).
    window.selectTheme(QStringLiteral("testpack"));
    window.applyNow();
    CHECK_EQ(controller.config().theme, std::string("testpack"));
    CHECK_EQ(controller.theme().assetDir, pack.lexically_normal().string());
    CHECK(controller.theme().surfaces.panel.has_value());

    // Saving the active pack writes its theme.toml in place.
    const PrefsSaveResult savedPack = saveThemeFile("testpack", packToml, "testpack");
    CHECK(savedPack.ok);
    CHECK_EQ(savedPack.path, (pack / "theme.toml").string());
    CHECK(readFile(pack / "theme.toml").find("[surfaces.panel]") != std::string::npos);

    // "Save as" copies the referenced assets into the new pack directory,
    // including frame strips, the banner and per-kind artwork.
    const PrefsSaveResult copied = saveThemeFile("copiedpack", packToml, "testpack");
    CHECK(copied.ok);
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "theme.toml"));
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "assets" / "panel.png"));
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "assets" / "frame.png"));
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "assets" / "banner.png"));
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "assets" / "cpu.png"));
    CHECK(std::filesystem::exists(themesDir() / "copiedpack" / "assets" / "icon.png"));
    const Theme copiedTheme = resolveTheme("copiedpack");
    CHECK(copiedTheme.surfaces.panel.has_value());
    if (copiedTheme.surfaces.panel)
        CHECK_EQ(copiedTheme.surfaces.panel->image, std::string("assets/panel.png"));
    CHECK(copiedTheme.surfaces.frameTop.has_value());
    CHECK(copiedTheme.surfaces.top.has_value());
    CHECK(copiedTheme.surfaces.panelByKind.contains("cpu"));
    CHECK(copiedTheme.surfaces.panelIcons.contains("cpu"));

    // A source pack whose asset is a symlink escaping the pack is not copied.
    const std::filesystem::path outside = root / "outside.png";
    {
        std::ofstream out(outside, std::ios::binary | std::ios::trunc);
        out << "outside";
    }
    const std::filesystem::path linkPack = themesDir() / "linkpack";
    std::filesystem::create_directories(linkPack / "assets", error);
    error.clear();
    std::filesystem::create_symlink(outside, linkPack / "assets" / "panel.png", error);
    if (!error) {
        {
            std::ofstream out(linkPack / "theme.toml", std::ios::trunc);
            out << "[surfaces.panel]\nimage = \"assets/panel.png\"\n";
        }
        const PrefsSaveResult refused =
            saveThemeFile("linkcopy", resolveThemeToml("linkpack"), "linkpack");
        CHECK(!refused.ok);
        CHECK(!std::filesystem::exists(themesDir() / "linkcopy" / "assets" / "panel.png"));
    }

    // The Theme page's metric/chart/meter controls write the theme document.
    auto *themePage = window.findChild<ThemePage *>();
    CHECK(themePage != nullptr);
    if (themePage) {
        auto *deleteButton =
            themePage->findChild<QPushButton *>(QStringLiteral("theme.delete"));
        CHECK(deleteButton != nullptr);
        // The active theme (testpack) lives in the user's themes directory.
        if (deleteButton)
            CHECK(deleteButton->isEnabled());
        auto *padding = themePage->findChild<QSpinBox *>(
            QStringLiteral("theme.metrics.panel_padding"));
        auto *gridOpacity = themePage->findChild<SliderRow *>(
            QStringLiteral("theme.graph.grid_opacity"));
        auto *style = themePage->findChild<QComboBox *>(QStringLiteral("theme.meter.style"));
        CHECK(padding != nullptr);
        CHECK(gridOpacity != nullptr);
        CHECK(style != nullptr);
        if (padding) {
            padding->setValue(9);
            window.applyNow();
            CHECK_EQ(controller.theme().metrics.panelPadding, 9);
        }
        if (gridOpacity) {
            // SliderRow::setValue is silent (programmatic); drive the inner
            // slider so the page's valueChanged path runs as for a user.
            auto *slider = gridOpacity->findChild<QSlider *>();
            CHECK(slider != nullptr);
            if (slider) {
                slider->setValue(50);
                window.applyNow();
                CHECK(controller.theme().graph.gridOpacity == 0.5);
            }
        }
        if (style) {
            const int flat = style->findData(QStringLiteral("flat"));
            CHECK(flat >= 0);
            QMetaObject::invokeMethod(style, "activated", Qt::DirectConnection,
                                      Q_ARG(int, flat));
            window.applyNow();
            CHECK(controller.theme().meter.style == MeterStyle::Flat);
        }
        auto *labelBold = themePage->findChild<QCheckBox *>(QStringLiteral("theme.label_bold"));
        auto *valueBold = themePage->findChild<QCheckBox *>(QStringLiteral("theme.value_bold"));
        CHECK(labelBold != nullptr);
        CHECK(valueBold != nullptr);
        if (labelBold) {
            labelBold->setChecked(false);
            window.applyNow();
            CHECK(!controller.theme().labelBold);
        }
        if (valueBold) {
            valueBold->setChecked(true);
            window.applyNow();
            CHECK(controller.theme().valueBold);
        }
        auto *clockBold = themePage->findChild<QCheckBox *>(QStringLiteral("theme.clock_bold"));
        CHECK(clockBold != nullptr);
        if (clockBold) {
            clockBold->setChecked(false);
            window.applyNow();
            CHECK(!controller.theme().clockBold);
        }
        auto *borderOpacity = themePage->findChild<SliderRow *>(
            QStringLiteral("theme.panel_border_opacity"));
        CHECK(borderOpacity != nullptr);
        if (borderOpacity) {
            auto *slider = borderOpacity->findChild<QSlider *>();
            CHECK(slider != nullptr);
            if (slider) {
                slider->setValue(25);
                window.applyNow();
                CHECK(controller.theme().panelBorderOpacity == 0.25);
            }
        }
        // A reload re-reads the active theme document, including the edits.
        themePage->reload();
        if (clockBold)
            CHECK(!clockBold->isChecked());
        // Unset accent swatches show the theme colour they follow.
        auto *clockColor = themePage->findChild<ColorSwatch *>(QStringLiteral("theme.clock"));
        auto *borderColor =
            themePage->findChild<ColorSwatch *>(QStringLiteral("theme.panel_border_color"));
        CHECK(clockColor && clockColor->color() == QColor(QString::fromStdString(
                                                       controller.theme().label)));
        CHECK(borderColor && borderColor->color() == QColor(QString::fromStdString(
                                                         controller.theme().muted)));
        if (padding)
            CHECK_EQ(padding->value(), 9);
        if (labelBold)
            CHECK(!labelBold->isChecked());
        if (valueBold)
            CHECK(valueBold->isChecked());
    }

    // ---- deleting user themes ---------------------------------------------
    // Only a copy in the user's themes directory is removable; the built-in
    // default, embedded presets and system packs are read-only.
    CHECK(userThemePath("default").empty());
    CHECK(userThemePath("nyz").empty());

    const std::filesystem::path flatTheme = themesDir() / "deletable.toml";
    {
        std::ofstream out(flatTheme, std::ios::trunc);
        out << "green = \"#00ff00\"\n";
    }
    CHECK_EQ(userThemePath("deletable"), flatTheme);
    std::string deleteError = "untouched";
    CHECK(deleteUserTheme("deletable", &deleteError));
    CHECK(!std::filesystem::exists(flatTheme));
    CHECK_EQ(deleteError, std::string("untouched"));

    const std::filesystem::path deletePack = themesDir() / "deletepack";
    std::filesystem::create_directories(deletePack / "assets", error);
    {
        std::ofstream out(deletePack / "theme.toml", std::ios::trunc);
        out << "green = \"#00ff00\"\n";
    }
    {
        std::ofstream out(deletePack / "assets" / "panel.png",
                          std::ios::binary | std::ios::trunc);
        out << "asset";
    }
    CHECK_EQ(userThemePath("deletepack"), deletePack);
    CHECK(deleteUserTheme("deletepack"));
    CHECK(!std::filesystem::exists(deletePack));

    // A flat preset and a pack with the same name are both removed, so the
    // shadowed form cannot resurface after the active one is deleted.
    const std::filesystem::path bothFlat = themesDir() / "both.toml";
    const std::filesystem::path bothPack = themesDir() / "both";
    {
        std::ofstream out(bothFlat, std::ios::trunc);
        out << "green = \"#00ff00\"\n";
    }
    std::filesystem::create_directories(bothPack, error);
    {
        std::ofstream out(bothPack / "theme.toml", std::ios::trunc);
        out << "green = \"#00ff00\"\n";
    }
    // The flat file resolves first, so it is the reported path.
    CHECK_EQ(userThemePath("both"), bothFlat);
    CHECK(deleteUserTheme("both"));
    CHECK(!std::filesystem::exists(bothFlat));
    CHECK(!std::filesystem::exists(bothPack));

    CHECK(!deleteUserTheme("default", &deleteError));
    CHECK(!deleteUserTheme("nyz", &deleteError));
    // A name that never existed is not silently accepted.
    CHECK(!deleteUserTheme("no-such-theme", &deleteError));
    CHECK(deleteError.find("user themes directory") != std::string::npos);

    // A symlink that resolves outside the themes directory is refused and the
    // target survives.
    const std::filesystem::path escaped = root / "escaped-theme";
    std::filesystem::create_directories(escaped, error);
    {
        std::ofstream out(escaped / "theme.toml", std::ios::trunc);
        out << "green = \"#00ff00\"\n";
    }
    const std::filesystem::path escapeLink = themesDir() / "escapepack";
    error.clear();
    std::filesystem::create_directory_symlink(escaped, escapeLink, error);
    if (!error) {
        CHECK(!userThemePath("escapepack").empty());
        CHECK(!deleteUserTheme("escapepack", &deleteError));
        CHECK(std::filesystem::exists(escaped / "theme.toml"));
    }

    // ---- krellix import ---------------------------------------------------
    const std::filesystem::path krellixRoot = root / "krellix" / "themes";
    const std::filesystem::path sourceTheme = krellixRoot / "Krellix Sample";
    std::filesystem::create_directories(sourceTheme / "assets", error);
    for (const char *asset : {"panel.png", "chart.png", "track.png", "krell.png", "cpu.png", "cpu-icon.png", "frame-top.png", "frame-bottom.png", "top-banner.png"}) {
        std::ofstream out(sourceTheme / "assets" / asset, std::ios::binary | std::ios::trunc);
        out << "asset " << asset;
    }
    {
        std::ofstream out(sourceTheme / "theme.json", std::ios::trunc);
        out << R"json({
  "name": "Krellix Sample",
  "colors": {
    "panel_bg": {
      "gradient": "linear",
      "stops": [[0.0, "#000000"], [0.5, "#112233"], [1.0, "#ffffff"]]
    },
    "chart_bg": "#800a0a0a",
    "chart_grid": "#334455",
    "text_primary": "#eeeeee",
    "text_secondary": "#999999",
    "text_clock": "#abcdef",
    "krell_track": "#80222222",
    "krell_indicator": "#ff0000",
    "chart_line_cpu": "#00ff00",
    "panel_border": "#556677",
    "text_meter_bg": "#010203",
    "net_krell_track": "#123456"
  },
  "fonts": {
    "label": {"family": "Inter", "size": 9, "bold": false},
    "value": {"family": "Inter", "size": 10, "bold": true},
    "time": {"family": "Inter", "size": 12}
  },
  "metrics": {
    "panel_padding": 6,
    "panel_border": 2,
    "krell_height": 10,
    "chart_height": 48,
    "chart_grid_lines": 3,
    "chart_grid_width": 2,
    "panel_icon_size": 16,
    "top_strip_height": 7,
    "top_strip_keep_aspect": true
  },
  "images": {
    "krell_track": "assets/track.png",
    "krell": {"image": "assets/krell.png", "frames": 4},
    "panel_icon_cpu": "assets/cpu-icon.png",
    "frame_top": "assets/frame-top.png",
    "frame_bottom": {"image": "assets/frame-bottom.png", "mode": "stretch"}
  },
  "surfaces": {
    "panel_bg": {"image": "assets/panel.png", "slice": 6},
    "panel_bg_top": {"image": "assets/top-banner.png"},
    "chart_bg": {"image": "assets/chart.png"},
    "panel_bg_cpu": {"image": "assets/cpu.png"}
  },
  "text_styles": {
    "text_primary": {"color": "#ffffff", "shadow": {"x": 1, "y": 1, "color": "#00000000"}}
  }
})json";
    }

    CHECK_EQ(krellixThemeRoot(), krellixRoot.string());
    CHECK_EQ(importedThemeName(sourceTheme.string()), std::string("krellix-sample"));
    CHECK_EQ(importedThemeName("/tmp/default"), std::string("krellix-theme"));
    CHECK_EQ(importedThemeName(std::string()), std::string("krellix-theme"));

    const ThemeImportResult imported = importKrellixTheme(sourceTheme.string());
    CHECK(imported.ok);
    CHECK_EQ(imported.name, std::string("krellix-sample"));
    CHECK(imported.notes.find("network krell colours") != std::string::npos);
    CHECK(imported.notes.find("per-panel surfaces") == std::string::npos);
    // `panel_bg_top` is the leading banner, not an unknown panel kind.
    CHECK(imported.notes.find("plugin-only panel kinds") == std::string::npos);
    // The banner is imported; its collapse on a short bar is a caveat, not an
    // unsupported feature.
    CHECK(imported.notes.find("top banner") == std::string::npos);
    CHECK(imported.caveats.find("top banner collapses") != std::string::npos);
    CHECK_EQ(resolveTheme("krellix-sample").textShadows.at("value").color, std::string("#00000000"));
    CHECK(imported.notes.find("gradient colours approximated") != std::string::npos);
    // Mapped since the accent keys exist, so no longer reported.
    CHECK(imported.notes.find("panel border colour") == std::string::npos);
    CHECK(imported.notes.find("clock text colour") == std::string::npos);
    CHECK(imported.notes.find("text meter background") == std::string::npos);

    const std::filesystem::path importedPack = themesDir() / "krellix-sample";
    CHECK(std::filesystem::exists(importedPack / "theme.toml"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "panel.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "chart.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "track.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "krell.png"));
    // A mapped CPU-specific surface is copied into the pack.
    CHECK(std::filesystem::exists(importedPack / "assets" / "cpu.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "cpu-icon.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "frame-top.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "frame-bottom.png"));
    CHECK(std::filesystem::exists(importedPack / "assets" / "top-banner.png"));

    const Theme importedTheme = resolveTheme("krellix-sample");
    // The three-stop gradient is now an area-weighted average (0.25 / 0.5 /
    // 0.25), not the stop nearest the middle.
    CHECK_EQ(importedTheme.background, std::string("#485159"));
    CHECK_EQ(importedTheme.foreground, std::string("#eeeeee"));
    CHECK_EQ(importedTheme.label, std::string("#999999"));
    CHECK_EQ(importedTheme.graphBackground, std::string("#0a0a0a"));
    CHECK(std::abs(importedTheme.graphBackgroundOpacity - 128.0 / 255.0) < 1e-6);
    CHECK_EQ(importedTheme.graph.gridColor, std::string("#334455"));
    CHECK(importedTheme.graph.gridOpacity == 1.0);
    CHECK(std::abs(importedTheme.graph.fillOpacity - 110.0 / 255.0) < 1e-6);
    CHECK_EQ(importedTheme.meter.track, std::string("#222222"));
    CHECK(std::abs(importedTheme.meter.trackOpacity - 128.0 / 255.0) < 1e-6);
    CHECK_EQ(importedTheme.meter.indicator, std::string("#ff0000"));
    CHECK(importedTheme.meter.style == MeterStyle::Slider);
    CHECK_EQ(importedTheme.green, std::string("#00ff00"));
    CHECK_EQ(importedTheme.fontFamily, std::string("Inter"));
    CHECK_EQ(importedTheme.fontSmall, 12);
    CHECK_EQ(importedTheme.fontNormal, 13);
    CHECK_EQ(importedTheme.fontLarge, 16);
    CHECK(!importedTheme.labelBold);
    CHECK(importedTheme.valueBold);
    CHECK_EQ(importedTheme.clock, std::string("#abcdef"));
    // The `time` font block has no `bold`, so xerotop's bold clock stays.
    CHECK(importedTheme.clockBold);
    CHECK_EQ(importedTheme.panelBorderColor, std::string("#556677"));
    CHECK(importedTheme.panelBorderOpacity == 1.0);
    CHECK_EQ(importedTheme.textMeterBg, std::string("#010203"));
    CHECK(importedTheme.textMeterBgOpacity == 1.0);
    CHECK_EQ(importedTheme.metrics.panelPadding, 6);
    CHECK_EQ(importedTheme.metrics.panelBorder, 2);
    CHECK_EQ(importedTheme.metrics.chartHeight, 48);
    CHECK_EQ(importedTheme.metrics.chartGridLines, 3);
    CHECK_EQ(importedTheme.metrics.chartGridWidth, 2);
    CHECK_EQ(importedTheme.metrics.iconWidth, 16);
    // krell_height 10 is slimmed to two thirds, as Krell::sizeHint() does.
    CHECK_EQ(importedTheme.metrics.meterHeight, 7);
    CHECK(importedTheme.surfaces.panel.has_value());
    CHECK(importedTheme.surfaces.panelByKind.contains("cpu"));
    CHECK(importedTheme.surfaces.panelIcons.contains("cpu"));
    CHECK(importedTheme.surfaces.frameTop.has_value());
    CHECK(importedTheme.surfaces.frameBottom.has_value());
    if (importedTheme.surfaces.frameTop)
        CHECK_EQ(importedTheme.surfaces.frameTop->mode, SurfaceMode::Tile);
    if (importedTheme.surfaces.frameBottom)
        CHECK_EQ(importedTheme.surfaces.frameBottom->mode, SurfaceMode::Stretch);
    CHECK(importedTheme.surfaces.top.has_value());
    if (importedTheme.surfaces.top) {
        CHECK_EQ(importedTheme.surfaces.top->height, 7);
        CHECK(importedTheme.surfaces.top->keepAspect);
    }
    if (importedTheme.surfaces.panel) {
        CHECK_EQ(importedTheme.surfaces.panel->mode, SurfaceMode::NineSlice);
        CHECK_EQ(importedTheme.surfaces.panel->slice, 6);
    }
    CHECK(importedTheme.surfaces.chart.has_value());
    if (importedTheme.surfaces.chart)
        CHECK_EQ(importedTheme.surfaces.chart->mode, SurfaceMode::Stretch);
    CHECK(importedTheme.surfaces.meterTrack.has_value());
    if (importedTheme.surfaces.meterTrack)
        CHECK_EQ(importedTheme.surfaces.meterTrack->mode, SurfaceMode::Tile);
    CHECK(importedTheme.surfaces.meterIndicator.has_value());
    if (importedTheme.surfaces.meterIndicator) {
        CHECK_EQ(importedTheme.surfaces.meterIndicator->mode, SurfaceMode::Stretch);
        CHECK_EQ(importedTheme.surfaces.meterIndicator->frames, 4);
    }

    // A collision asks for another name instead of overwriting.
    const ThemeImportResult collision = importKrellixTheme(sourceTheme.string());
    CHECK(!collision.ok);
    CHECK(collision.nameTaken);
    const ThemeImportResult retried =
        importKrellixTheme(sourceTheme.string(), std::string("krellix-copy"));
    CHECK(retried.ok);
    CHECK_EQ(retried.name, std::string("krellix-copy"));
    CHECK(std::filesystem::exists(themesDir() / "krellix-copy" / "theme.toml"));

    CHECK(!importKrellixTheme(sourceTheme.string(), std::string("bad/name")).ok);

    // Paths that escape the theme, missing artwork and invalid JSON all fail
    // closed, and a failed import leaves no half-written pack behind.
    const auto writeBadTheme = [&](const std::string &name, const std::string &json) {
        const std::filesystem::path dir = krellixRoot / name;
        std::filesystem::create_directories(dir, error);
        std::ofstream out(dir / "theme.json", std::ios::trunc);
        out << json;
        return dir;
    };

    const auto unsafe = writeBadTheme(
        "unsafe-path", R"json({"images":{"panel_bg":"../escape.png"}})json");
    const ThemeImportResult unsafeResult = importKrellixTheme(unsafe.string());
    CHECK(!unsafeResult.ok);
    CHECK(unsafeResult.error.find("unsafe") != std::string::npos);
    CHECK(!std::filesystem::exists(themesDir() / "unsafe-path"));

    const auto missing = writeBadTheme(
        "missing-asset", R"json({"images":{"panel_bg":"assets/nope.png"}})json");
    const ThemeImportResult missingResult = importKrellixTheme(missing.string());
    CHECK(!missingResult.ok);
    CHECK(missingResult.error.find("missing") != std::string::npos);

    const auto broken = writeBadTheme("broken-json", "{");
    const ThemeImportResult brokenResult = importKrellixTheme(broken.string());
    CHECK(!brokenResult.ok);
    CHECK(brokenResult.error.find("JSON") != std::string::npos);

    const auto empty = writeBadTheme("empty-json", "");
    const ThemeImportResult emptyResult = importKrellixTheme(empty.string());
    CHECK(!emptyResult.ok);
    CHECK(emptyResult.error.find("empty") != std::string::npos);

    const std::filesystem::path noJson = krellixRoot / "no-json";
    std::filesystem::create_directories(noJson, error);
    const ThemeImportResult noJsonResult = importKrellixTheme(noJson.string());
    CHECK(!noJsonResult.ok);
    CHECK(noJsonResult.error.find("theme.json") != std::string::npos);

    // A sparse theme inherits krellix's defaults, not xerotop's.
    const auto sparse = writeBadTheme("sparse-defaults",
                                      R"json({"colors":{"panel_bg":"#101010"}})json");
    const ThemeImportResult sparseResult = importKrellixTheme(sparse.string());
    CHECK(sparseResult.ok);
    const Theme sparseTheme = resolveTheme("sparse-defaults");
    CHECK_EQ(sparseTheme.metrics.panelPadding, 4);
    CHECK_EQ(sparseTheme.metrics.panelSpacing, 2);
    CHECK_EQ(sparseTheme.metrics.panelBorder, 1);
    CHECK_EQ(sparseTheme.metrics.chartHeight, 32);
    CHECK_EQ(sparseTheme.metrics.chartGridLines, 5);
    CHECK_EQ(sparseTheme.metrics.chartGridWidth, 1);
    CHECK_EQ(sparseTheme.metrics.iconWidth, 16);
    CHECK_EQ(sparseTheme.metrics.meterHeight, 5);
    CHECK(std::abs(sparseTheme.graph.fillOpacity - 110.0 / 255.0) < 1e-6);
    // Absent grid/track keys keep xerotop's faint defaults, while absent font
    // weights use krellix's convention (normal labels, bold values).
    CHECK_EQ(sparseTheme.graph.gridColor, std::string("#667788"));
    CHECK(sparseTheme.graph.gridOpacity == 0.18);
    CHECK(sparseTheme.meter.trackOpacity == 0.10);
    CHECK(!sparseTheme.labelBold);
    CHECK(sparseTheme.valueBold);
    CHECK(sparseTheme.clock.empty());
    CHECK(sparseTheme.clockBold);
    CHECK(sparseTheme.panelBorderColor.empty());
    CHECK(sparseTheme.textMeterBg.empty());

    // The clock colour falls back to text_styles, the weight follows the time
    // font, and translucent accents keep their alpha.
    const auto accents = writeBadTheme("accents", R"json({
      "colors": {"panel_border": "#80112233", "text_meter_bg": "#40445566"},
      "text_styles": {"text_clock": {"color": "#fedcba"}},
      "fonts": {"time": {"bold": false}}
    })json");
    CHECK(importKrellixTheme(accents.string()).ok);
    const Theme accentTheme = resolveTheme("accents");
    CHECK_EQ(accentTheme.clock, std::string("#fedcba"));
    CHECK(!accentTheme.clockBold);
    CHECK_EQ(accentTheme.panelBorderColor, std::string("#112233"));
    CHECK(std::abs(accentTheme.panelBorderOpacity - 128.0 / 255.0) < 1e-6);
    CHECK_EQ(accentTheme.textMeterBg, std::string("#445566"));
    CHECK(std::abs(accentTheme.textMeterBgOpacity - 64.0 / 255.0) < 1e-6);

    // krell_height is slimmed, so 12 becomes 8.
    const auto taller = writeBadTheme("krell-height",
                                      R"json({"metrics":{"krell_height":12}})json");
    CHECK(importKrellixTheme(taller.string()).ok);
    CHECK_EQ(resolveTheme("krell-height").metrics.meterHeight, 8);

    // A banner surface alone draws nothing: krellix keys the strip off the
    // `top_strip_height` metric, so nothing is imported without one.
    const auto banner = writeBadTheme(
        "banner-no-height", R"json({"surfaces": {"panel_bg_top": {"image": "assets/top.png"}}})json");
    std::filesystem::create_directories(banner / "assets", error);
    {
        std::ofstream out(banner / "assets" / "top.png", std::ios::binary | std::ios::trunc);
        out << "asset top";
    }
    const ThemeImportResult bannerResult = importKrellixTheme(banner.string());
    CHECK(bannerResult.ok);
    CHECK(!resolveTheme("banner-no-height").surfaces.top.has_value());
    CHECK(bannerResult.notes.find("plugin-only panel kinds") == std::string::npos);
    CHECK(bannerResult.caveats.empty());

    // A narrow gradient segment cannot dominate a long one: the red stop at
    // 0.05 covers half the ramp, so it still contributes to the average instead
    // of being skipped as "not the middle stop".
    const auto gradient = writeBadTheme("gradient-weight", R"json({
      "colors": {"panel_bg": {"stops": [[0.0, "#000000"], [0.05, "#ff0000"],
                                        [1.0, "#000000"]]}}
    })json");
    CHECK(importKrellixTheme(gradient.string()).ok);
    CHECK_EQ(resolveTheme("gradient-weight").background, std::string("#800000"));

    // Each unmapped krellix feature is reported by name.
    const auto notesTheme = writeBadTheme("notes-check", R"json({
      "colors": {"panel_border": "#111111", "text_clock": "#ffffff",
                 "text_meter_bg": "#000000", "net_krell_track": "#123456"},
      "surfaces": {"panel_bg_krellpkg": {"image": "plugin.png"},
                   "weird": {"image": "x.png"}},
      "images": {"frame_unknown": "frame.png", "panel_icon_weather": "weather.png",
                 "mystery": "mystery.png"},
      "text_styles": {"text_primary": {"color": "#ffffff",
                                       "shadow": {"x": 1, "y": 1, "color": "#00000080"}}}
    })json");
    const ThemeImportResult notesResult = importKrellixTheme(notesTheme.string());
    CHECK(notesResult.ok);
    for (const char *note :
         {"plugin-only panel kinds", "extra surfaces", "extra frame strips",
          "plugin-only panel icons", "extra images", "network krell colours"})
        CHECK(notesResult.notes.find(note) != std::string::npos);

    // A chart overlay shadow is a text style too, and has no xerotop target.
    const auto overlayShadow = writeBadTheme("overlay-shadow", R"json({
      "text_styles": {"chart_overlay": {"shadow": {"x": 1, "y": 1, "color": "#80000000"}}}
    })json");
    const ThemeImportResult overlayResult = importKrellixTheme(overlayShadow.string());
    CHECK(overlayResult.ok);
    CHECK(overlayResult.notes.find("text_accent/chart_overlay shadows") != std::string::npos);

    // ---- gkrellm import ---------------------------------------------------
    const std::filesystem::path gkrellmHome = root / "gkrellm-home";
    std::filesystem::create_directories(gkrellmHome / ".gkrellm2" / "themes", error);
    const char *homeEnv = std::getenv("HOME");
    const bool hadHome = homeEnv != nullptr;
    const std::string savedHome = hadHome ? homeEnv : "";
    setenv("HOME", gkrellmHome.c_str(), 1);
    CHECK_EQ(gkrellmThemeRoot(),
             (gkrellmHome / ".gkrellm2" / "themes").string());
    if (hadHome)
        setenv("HOME", savedHome.c_str(), 1);
    else
        unsetenv("HOME");

    const std::filesystem::path gkrellmRoot = root / "gkrellm" / "themes";
    const std::filesystem::path gkrellmSource = gkrellmRoot / "Gkrellm Sample";
    std::filesystem::create_directories(gkrellmSource, error);
    {
        std::ofstream out(gkrellmSource / "gkrellmrc", std::ios::trunc);
        out << R"rc(
# a theme with every reportable feature
author = "Tester <t@example.com>"
chart_in_color = #123456
chart_out_color = red
normal_font = fixed
theme_alternatives = 2
bg_grid_mode = 1
allow_scaling = true
frame_top_overlap = 1
button_panel_border = 1,1,1,1
krell_slider_expand = bar-mode

StylePanel *.textcolor = #aabbcc #000000 shadow
StylePanel *.alt_textcolor = #112233 #000000 none
StyleMeter *.textcolor = white #010203 shadow
StyleMeter *.alt_textcolor = #red #000000 none
StyleMeter *.font = normal_font
StyleMeter clock.textcolor = #fedcba #111111 shadow
StyleChart *.textcolor = #778899 #000000 shadow
StyleBogus foo.bar = 1
StylePanel missing-dot
)rc";
    }
    for (const char *art : {"data_in.png", "bg_separator.png", "decal_misc.png",
                            "button_panel_in.png", "spacer_top.png", "cap_top.png",
                            "krell_panel.png"}) {
        std::ofstream out(gkrellmSource / art, std::ios::binary | std::ios::trunc);
        out << "unused";
    }
    std::filesystem::create_directories(gkrellmSource / "swap", error);
    std::filesystem::create_directories(gkrellmSource / "weather", error);
    {
        std::ofstream out(gkrellmSource / "swap" / "bg_meter.png",
                          std::ios::binary | std::ios::trunc);
        out << "unused";
        std::ofstream plugin(gkrellmSource / "weather" / "bg_panel.png",
                             std::ios::binary | std::ios::trunc);
        plugin << "unused";
    }
    // A JPEG whose name says .png must be probed by content, like the corpus
    // theme whose bg_meter.png is really a JPEG.
    {
        QImage image(1, 1, QImage::Format_RGB32);
        image.fill(0xff0000);
        CHECK(image.save(QString::fromStdString((gkrellmSource / "bg_panel.png").string()),
                         "JPEG"));
    }

    CHECK_EQ(importedGkrellmThemeName(gkrellmSource.string()), std::string("gkrellm-sample"));
    CHECK_EQ(importedGkrellmThemeName("/tmp/My Theme"), std::string("my-theme"));
    CHECK_EQ(importedGkrellmThemeName("/tmp/gtk/My Theme/gkrellm2"), std::string("my-theme"));
    CHECK_EQ(importedGkrellmThemeName("/tmp/gtk/My Theme/gkrellm2/"), std::string("my-theme"));
    CHECK_EQ(importedGkrellmThemeName("/tmp/default"), std::string("gkrellm-theme"));
    CHECK_EQ(importedGkrellmThemeName(std::string()), std::string("gkrellm-theme"));

    const ThemeImportResult gkrellmImported = importGkrellmTheme(gkrellmSource.string());
    CHECK(gkrellmImported.ok);
    CHECK_EQ(gkrellmImported.name, std::string("gkrellm-sample"));
    for (const char *note :
         {"author dropped", "fonts (obsolete since gkrellm 2.2)", "theme alternatives",
          "data textures", "bg_separator", "decals", "buttons", "spacers", "cap images",
          "panel krells", "krell slider settings", "frame overlaps", "button borders",
          "grid mode", "scaling", "swap/fs/cal/timer art", "plugin monitors",
          "artwork surfaces", "2 unparsed gkrellmrc lines"}) {
        CHECK(gkrellmImported.notes.find(note) != std::string::npos);
    }
    CHECK(gkrellmImported.caveats.empty());

    const Theme gkrellmTheme = resolveTheme("gkrellm-sample");
    CHECK_EQ(gkrellmTheme.label, std::string("#aabbcc"));
    CHECK_EQ(gkrellmTheme.foreground, std::string("#ffffff"));
    CHECK_EQ(gkrellmTheme.muted, std::string("#ff0000"));
    CHECK_EQ(gkrellmTheme.clock, std::string("#fedcba"));
    CHECK_EQ(gkrellmTheme.green, std::string("#123456"));
    CHECK_EQ(gkrellmTheme.cyan, std::string("#123456"));
    CHECK_EQ(gkrellmTheme.amber, std::string("#ff0000"));
    CHECK_EQ(gkrellmTheme.red, std::string("#ff0000"));
    CHECK_EQ(gkrellmTheme.violet, std::string("#881a2b"));
    CHECK_EQ(gkrellmTheme.ledOn, std::string("#2a4867"));
    CHECK_EQ(gkrellmTheme.textShadows.at("label").color, std::string("#000000"));
    CHECK_EQ(gkrellmTheme.textShadows.at("value").color, std::string("#010203"));
    CHECK_EQ(gkrellmTheme.textShadows.at("clock").color, std::string("#111111"));
    CHECK(!gkrellmTheme.surfaces.hasAny());
    CHECK_EQ(gkrellmTheme.assetDir,
             (themesDir() / "gkrellm-sample").lexically_normal().string());

    // A collision asks for another name instead of overwriting.
    const ThemeImportResult gkrellmCollision = importGkrellmTheme(gkrellmSource.string());
    CHECK(!gkrellmCollision.ok);
    CHECK(gkrellmCollision.nameTaken);
    const ThemeImportResult gkrellmRetried =
        importGkrellmTheme(gkrellmSource.string(), std::string("gkrellm-copy"));
    CHECK(gkrellmRetried.ok);
    CHECK(std::filesystem::exists(themesDir() / "gkrellm-copy" / "theme.toml"));
    CHECK(!importGkrellmTheme(gkrellmSource.string(), std::string("bad/name")).ok);

    // A theme with no gkrellmrc still inherits gkrellm's base-theme text
    // defaults (not xerotop's palette and not the built-in no-theme look).
    const std::filesystem::path gkrellmSparse = gkrellmRoot / "Sparse";
    std::filesystem::create_directories(gkrellmSparse, error);
    const ThemeImportResult sparseGkrellm = importGkrellmTheme(gkrellmSparse.string());
    CHECK(sparseGkrellm.ok);
    const Theme sparseGkrellmTheme = resolveTheme("sparse");
    CHECK_EQ(sparseGkrellmTheme.label, std::string("#ffffff"));
    CHECK_EQ(sparseGkrellmTheme.foreground, std::string("#ffeac4"));
    CHECK_EQ(sparseGkrellmTheme.muted, std::string("#f5deb3"));
    CHECK_EQ(sparseGkrellmTheme.clock, std::string("#ffeac4"));
    CHECK(!sparseGkrellmTheme.surfaces.hasAny());
    CHECK(sparseGkrellm.notes.empty());
    CHECK(sparseGkrellm.caveats.empty());

    // A textcolour line gkrellm would reject is counted and must not mask the
    // base-theme value it would otherwise fall through to.
    const std::filesystem::path gkrellmBroken = gkrellmRoot / "Broken Colour";
    std::filesystem::create_directories(gkrellmBroken, error);
    {
        std::ofstream out(gkrellmBroken / "gkrellmrc", std::ios::trunc);
        out << "StyleMeter *.textcolor = #123456\n"
               "StylePanel *.alt_textcolor = #abcdef #000000 shadow\n";
    }
    const ThemeImportResult brokenGkrellm = importGkrellmTheme(gkrellmBroken.string());
    CHECK(brokenGkrellm.ok);
    CHECK_EQ(brokenGkrellm.notes, std::string("1 unparsed gkrellmrc line"));
    const Theme brokenGkrellmTheme = resolveTheme("broken-colour");
    CHECK_EQ(brokenGkrellmTheme.foreground, std::string("#ffeac4"));
    CHECK_EQ(brokenGkrellmTheme.muted, std::string("#f5deb3"));
    CHECK_EQ(brokenGkrellmTheme.clock, std::string("#ffeac4"));

    // A theme's `*` line reaches the clock unless the theme also overrides the
    // clock exactly, just like gkrellm's style propagation.
    const std::filesystem::path gkrellmGlobal = gkrellmRoot / "Global";
    std::filesystem::create_directories(gkrellmGlobal, error);
    {
        std::ofstream out(gkrellmGlobal / "gkrellmrc", std::ios::trunc);
        out << "StyleMeter *.textcolor = #010203 #040506 shadow\n";
    }
    CHECK(importGkrellmTheme(gkrellmGlobal.string()).ok);
    const Theme globalGkrellmTheme = resolveTheme("global");
    CHECK_EQ(globalGkrellmTheme.foreground, std::string("#010203"));
    CHECK_EQ(globalGkrellmTheme.clock, std::string("#010203"));
    CHECK_EQ(globalGkrellmTheme.textShadows.at("value").color, std::string("#040506"));
    CHECK_EQ(globalGkrellmTheme.textShadows.at("clock").color, std::string("#040506"));

    // Oversized rc files fail closed and leave no pack behind.
    const std::filesystem::path gkrellmLarge = gkrellmRoot / "Too Large";
    std::filesystem::create_directories(gkrellmLarge, error);
    {
        std::ofstream out(gkrellmLarge / "gkrellmrc", std::ios::trunc);
        out << std::string(65 * 1024, '#');
    }
    const ThemeImportResult largeGkrellm = importGkrellmTheme(gkrellmLarge.string());
    CHECK(!largeGkrellm.ok);
    CHECK(largeGkrellm.error.find("64 KiB") != std::string::npos);
    CHECK(!std::filesystem::exists(themesDir() / "too-large"));

    // ---- floating placement ----------------------------------------------
    // The bar owns its placement and persists a drag itself. Prefs rebases
    // those keys, and a later Save adopts the bar's write instead of warning
    // about an external change.
    Config floating = controller.config();
    floating.bar.floating = true;
    floating.bar.x = 77;
    floating.bar.y = 33;
    CHECK(controller.apply(std::move(floating), controller.theme()).ok);
    CHECK_EQ(window.doc().getBool("bar.floating", false), true);
    CHECK_EQ(window.doc().getInt("bar.x", 0), 77);
    CHECK_EQ(window.doc().getInt("bar.y", 0), 33);

    auto *general = window.findChild<GeneralPage *>();
    CHECK(general != nullptr);
    auto *floatingBox =
        general ? general->findChild<QCheckBox *>(QStringLiteral("bar.floating")) : nullptr;
    auto *freeX = general ? general->findChild<QSpinBox *>(QStringLiteral("bar.x")) : nullptr;
    auto *freeY = general ? general->findChild<QSpinBox *>(QStringLiteral("bar.y")) : nullptr;
    CHECK(floatingBox && floatingBox->isChecked());
    CHECK(freeX && freeX->isEnabled() && freeX->value() == 77);
    CHECK(freeY && freeY->isEnabled() && freeY->value() == 33);

    CHECK(saveBarPlacement(true, 77, 33).ok);
    window.doc().setInt("bar.thickness", 43);
    window.markDirty(QStringLiteral("bar.thickness"));
    window.save();
    const std::string placed = readFile(configPath());
    CHECK(placed.find("floating = true") != std::string::npos);
    CHECK(placed.find("x = 77") != std::string::npos);
    CHECK(placed.find("y = 33") != std::string::npos);
    CHECK(placed.find("thickness = 43") != std::string::npos);

    // Turning free mode off in the page disables the position fields live.
    if (floatingBox) {
        floatingBox->setChecked(false);
        window.applyNow();
        CHECK(!controller.config().bar.floating);
        CHECK(freeX && !freeX->isEnabled());
        CHECK(freeY && !freeY->isEnabled());
    }

    // ---- fixed length ----------------------------------------------------
    // `bar.length` is either "full" or a pixel count, and the page must read
    // both: the bar echoes every edit back as a reload.
    auto *lengthMode =
        general ? general->findChild<QComboBox *>(QStringLiteral("bar.length_mode")) : nullptr;
    auto *lengthPx =
        general ? general->findChild<QSpinBox *>(QStringLiteral("bar.length")) : nullptr;
    CHECK(lengthMode && lengthPx);
    if (lengthMode && lengthPx) {
        CHECK(controller.config().bar.length.full);
        lengthMode->setCurrentIndex(1);
        window.applyNow();
        CHECK(!controller.config().bar.length.full);
        CHECK_EQ(controller.config().bar.length.px, 600);
        general->reload();
        CHECK_EQ(lengthMode->currentIndex(), 1);
        CHECK(lengthPx->isEnabled());

        lengthPx->setValue(900);
        window.applyNow();
        general->reload();
        CHECK_EQ(controller.config().bar.length.px, 900);
        CHECK_EQ(lengthPx->value(), 900);
        CHECK_EQ(lengthMode->currentIndex(), 1);

        // Going to full and back keeps the chosen length.
        lengthMode->setCurrentIndex(0);
        window.applyNow();
        general->reload();
        CHECK(controller.config().bar.length.full);
        CHECK_EQ(lengthMode->currentIndex(), 0);
        lengthMode->setCurrentIndex(1);
        window.applyNow();
        CHECK_EQ(controller.config().bar.length.px, 900);
    }

    std::filesystem::remove_all(root, error);

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all prefs checks passed\n";
    return 0;
}
