// Exercises the in-process prefs window against a real BarController: live
// applies, theme edits and the comment-preserving save path.

#include <algorithm>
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
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>

#include "bar_controller.h"
#include "bar_window.h"
#include "bridge.h"
#include "config.h"
#include "gkrellm_default_art.h"
#include "gkrellm_import.h"
#include "pages/general.h"
#include "pages/theme.h"
#include "prefs_window.h"
#include "slider_row.h"
#include "theme.h"
#include "theme_import.h"
#include "settings_import.h"
#include "widgets.h"
#include "widgets/meter_widgets.h"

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

QImage renderBar(QWidget &bar) {
    QImage image(bar.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    bar.render(&painter);
    painter.end();
    return image;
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
        auto *corner = themePage->findChild<QComboBox *>(
            QStringLiteral("theme.chart_text_corner"));
        CHECK(corner != nullptr);
        if (corner) {
            const int topRight = corner->findData(QStringLiteral("top-right"));
            CHECK(topRight >= 0);
            if (topRight >= 0) {
                corner->setCurrentIndex(topRight);
                window.applyNow();
                CHECK_EQ(controller.theme().chartTextCorner,
                         std::optional<OverlayTextCorner>(OverlayTextCorner::TopRight));
            }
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

    // A krellix install often names the directory "default"; the theme's own
    // name is the useful suggestion, not the directory name.
    const std::filesystem::path namedDefault = krellixRoot / "default";
    std::filesystem::create_directories(namedDefault, error);
    {
        std::ofstream out(namedDefault / "theme.json", std::ios::trunc);
        out << R"json({"name": "Ocean Sunset"})json";
    }
    CHECK_EQ(importedThemeName(namedDefault.string()), std::string("ocean-sunset"));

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
    // Source-app chart scaling is written as pack data only.
    CHECK(resolveTheme("krellix-sample").graph.scaleProfile == ScaleProfile::Krellix);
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
    const std::string rootPath = gkrellmThemeRoot();
    // Default is the system gkrellm themes dir when present; otherwise fall back
    // to the user's ~/.gkrellm2/themes.
    std::error_code systemEc;
    if (std::filesystem::is_directory("/usr/share/gkrellm2/themes", systemEc))
        CHECK_EQ(rootPath, std::string("/usr/share/gkrellm2/themes"));
    else
        CHECK_EQ(rootPath, (gkrellmHome / ".gkrellm2" / "themes").string());
    if (hadHome)
        setenv("HOME", savedHome.c_str(), 1);
    else
        unsetenv("HOME");

    // Every always-inherited GKrellM image must be embedded; default-only art
    // is deliberately not part of this list.
    {
        const auto embedded = gkrellmDefaultResourcePaths();
        const auto fallbacks = gkrellmFallbackResourcePaths();
        CHECK(!fallbacks.empty());
        for (const std::string &relative : fallbacks) {
            if (std::find(embedded.begin(), embedded.end(), relative) == embedded.end())
                std::cerr << "missing embedded fallback: " << relative << '\n';
            CHECK(std::find(embedded.begin(), embedded.end(), relative) != embedded.end());
        }
    }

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
chart_width_ref = 55
frame_left_width = 4
frame_right_width = 6
normal_font = fixed
theme_alternatives = 2
bg_grid_mode = 1
rx_led_x = 2
rx_led_y = 7
tx_led_x = -4
tx_led_y = 8
allow_scaling = true
frame_top_overlap = 1
button_panel_border = 1,1,1,1
krell_slider_expand = bar-mode

StylePanel *.textcolor = #aabbcc #000000 shadow
StylePanel *.alt_textcolor = #112233 #000000 none
StylePanel *.margins = 1,3,2,2
StylePanel *.label_position = 50
StylePanel *.label_yoff = 2
StyleMeter *.textcolor = white #010203 shadow
StyleMeter *.alt_textcolor = #red #000000 none
StyleMeter *.font = normal_font
StyleMeter clock.textcolor = #fedcba #111111 shadow
StyleChart *.textcolor = #778899 #000000 shadow
StyleChart *.alt_textcolor = #a1b2c3 #000000 shadow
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
    // Credit files: the small text ones are kept, oversized and executable
    // ones are skipped rather than smuggled into the imported pack.
    for (const char *credit : {"README.md", "COPYING", "LICENSE.txt", "notes.txt"}) {
        std::ofstream out(gkrellmSource / credit, std::ios::trunc);
        out << "credit for " << credit << '\n';
    }
    {
        std::ofstream big(gkrellmSource / "BIG.txt", std::ios::trunc);
        big << std::string(65 * 1024, 'x');
        const std::filesystem::path executable = gkrellmSource / "readme-exec.txt";
        std::ofstream out(executable, std::ios::trunc);
        out << "do not copy\n";
        out.close();
        std::filesystem::permissions(
            executable, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write |
                            std::filesystem::perms::owner_exec);
    }
    // Alternative 1 provides only overrides; unspecified values must inherit
    // the base gkrellmrc (GKrellM applies base then alternative on top).
    {
        std::ofstream rc(gkrellmSource / "gkrellmrc_1");
        rc << R"rc(chart_in_color = #00ff00
chart_out_color = #0000ff
bg_grid_mode = 0
chart_in_color_grid = #00aa00
chart_out_color_grid = #bb0000
StylePanel *.textcolor = #00aa55 #000000 shadow
)rc";
    }
    {
        QImage image(2, 1, QImage::Format_ARGB32);
        image.fill(QColor(0, 255, 0));
        CHECK(image.save(QString::fromStdString((gkrellmSource / "data_in_1.png").string()), "PNG"));
    }
    // A valid grid image shared by all variants so both grid modes can be
    // checked: base mode 1 suppresses top/bottom lines, variant 1 mode 0 keeps them.
    {
        QImage image(4, 1, QImage::Format_ARGB32);
        image.fill(QColor(40, 60, 80, 200));
        CHECK(image.save(QString::fromStdString((gkrellmSource / "bg_grid.png").string()), "PNG"));
    }
    std::filesystem::create_directories(gkrellmSource / "net", error);
    {
        // Four 2x3 frames: rx_off, rx_on, tx_off, tx_on.
        QImage image(2, 12, QImage::Format_ARGB32);
        image.fill(Qt::transparent);
        for (int y = 0; y < 12; ++y)
            for (int x = 0; x < 2; ++x)
                image.setPixelColor(x, y, QColor(y < 3 ? Qt::darkGreen
                                                 : y < 6 ? Qt::green
                                                 : y < 9 ? Qt::darkYellow
                                                         : Qt::yellow));
        CHECK(image.save(QString::fromStdString(
                             (gkrellmSource / "net" / "decal_net_leds.png").string()),
                         "PNG"));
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
    if (!gkrellmImported.ok) std::cerr << "GKRELLM IMPORT ERROR: " << gkrellmImported.error << "\n";
    CHECK(gkrellmImported.ok);
    CHECK_EQ(gkrellmImported.name, std::string("gkrellm-sample"));
    CHECK_EQ(gkrellmImported.names.size(), static_cast<std::size_t>(3));
    CHECK_EQ(gkrellmImported.names[0], std::string("gkrellm-sample"));
    CHECK_EQ(gkrellmImported.names[1], std::string("gkrellm-sample-1"));
    CHECK_EQ(gkrellmImported.names[2], std::string("gkrellm-sample-2"));
    for (const std::string &importedName : gkrellmImported.names)
        CHECK(resolveTheme(importedName).graph.scaleProfile == ScaleProfile::Gkrellm);
    for (const char *note :
         {"fonts (obsolete since gkrellm 2.2)",
          "unreadable data textures", "bg_separator", "decals", "buttons", "spacers",
          "cap images", "frame overlaps", "button borders", "scaling",
          "swap/fs/cal/timer art", "plugin monitors", "oversized credit files skipped",
          "executable credit files skipped", "2 unparsed gkrellmrc lines"}) {
        CHECK(gkrellmImported.notes.find(note) != std::string::npos);
    }
    CHECK(gkrellmImported.notes.find("author dropped") == std::string::npos);
    CHECK(gkrellmImported.notes.find("theme alternatives") == std::string::npos);
    CHECK(gkrellmImported.notes.find("panel krells") == std::string::npos);
    CHECK(gkrellmImported.notes.find("krell slider settings") == std::string::npos);
    CHECK(gkrellmImported.notes.find("chart width limits") == std::string::npos);
    CHECK(gkrellmImported.notes.find("data textures (not imported)") == std::string::npos);
    CHECK(gkrellmImported.notes.find("grid mode") == std::string::npos);
    CHECK(gkrellmImported.notes.find("chart grid colours") == std::string::npos);
    CHECK(gkrellmImported.caveats.empty());
    CHECK(gkrellmImported.allowScaling);
    // chart 100 + left 4 + right 6 + panel margins 1+3.
    CHECK_EQ(gkrellmImported.suggestedThickness, std::optional<int>(114));

    const Theme gkrellmTheme = resolveTheme("gkrellm-sample");
    CHECK_EQ(gkrellmTheme.author, std::string("Tester <t@example.com>"));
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
    // GKrellM's label placement and chart text colours are imported, and its
    // chart-carried readings become the theme's overlay default.
    CHECK_EQ(gkrellmTheme.headingPosition, 50);
    CHECK_EQ(gkrellmTheme.headingYoff, 2);
    CHECK_EQ(gkrellmTheme.chartText, std::string("#778899"));
    CHECK_EQ(gkrellmTheme.chartTextAlt, std::string("#a1b2c3"));
    CHECK_EQ(gkrellmTheme.chartTextOverlay, std::optional<bool>(true));
    // The 1x1 JPEG named .png is probed by content and sampled for the bar.
    const auto [bgRed, bgGreen, bgBlue] = parseHex(gkrellmTheme.background);
    CHECK(bgRed > 200 && bgGreen < 80 && bgBlue < 80);
    CHECK(gkrellmTheme.surfaces.panel.has_value());
    if (gkrellmTheme.surfaces.panel) {
        CHECK_EQ(gkrellmTheme.surfaces.panel->image, std::string("bg_panel.png"));
        CHECK(gkrellmTheme.surfaces.panel->mode == SurfaceMode::NineSlice);
        CHECK_EQ(gkrellmTheme.surfaces.panel->sliceLeft, 0);
        CHECK_EQ(gkrellmTheme.surfaces.panel->sliceRight, 0);
        CHECK_EQ(gkrellmTheme.surfaces.panel->sliceTop, 2);
        CHECK_EQ(gkrellmTheme.surfaces.panel->sliceBottom, 1);
    }
    // Missing frame art falls back to GKrellM's built-in default frame strips.
    CHECK(gkrellmTheme.surfaces.frameTop.has_value());
    // GKrellM's root `*` images are list heads, so omitted bg_chart/bg_panel
    // slots inherit the compiled-in base art rather than leaving no surface.
    CHECK(gkrellmTheme.surfaces.chart);
    if (gkrellmTheme.surfaces.chart)
        CHECK_EQ(gkrellmTheme.surfaces.chart->image, std::string("bg_chart.png"));
    CHECK(gkrellmTheme.surfaces.grid);
    if (gkrellmTheme.surfaces.grid) {
        CHECK_EQ(gkrellmTheme.surfaces.grid->image, std::string("bg_grid.png"));
        CHECK(gkrellmTheme.surfaces.grid->mode == SurfaceMode::Stretch);
    }
    CHECK(gkrellmTheme.surfaces.meterIndicator);
    if (gkrellmTheme.surfaces.meterIndicator)
        CHECK_EQ(gkrellmTheme.surfaces.meterIndicator->image, std::string("krell_panel.png"));
    const auto sampleCpuPanel = gkrellmTheme.surfaces.panelByKind.find("cpu");
    CHECK(sampleCpuPanel != gkrellmTheme.surfaces.panelByKind.end());
    if (sampleCpuPanel != gkrellmTheme.surfaces.panelByKind.end())
        CHECK_EQ(sampleCpuPanel->second.image, std::string("bg_panel.png"));
    CHECK_EQ(gkrellmTheme.metrics.panelPadding, 2);
    CHECK_EQ(gkrellmTheme.graph.fillOpacity, 1.0);
    // GKrellM's bg_grid becomes a grid surface with the sampled colour as its
    // fallback; mode 1 inhibits the top/bottom lines.
    CHECK_EQ(gkrellmTheme.metrics.chartGridLines, 4);
    CHECK_EQ(gkrellmTheme.metrics.chartGridWidth, 1);
    CHECK_EQ(gkrellmTheme.graph.gridColor, std::string("#283c50"));
    CHECK(!gkrellmTheme.graph.gridTopBottom);
    CHECK(gkrellmTheme.graph.inGridColor.empty());
    CHECK(gkrellmTheme.graph.outGridColor.empty());
    CHECK(gkrellmTheme.surfaces.netLeds.has_value());
    if (gkrellmTheme.surfaces.netLeds) {
        CHECK_EQ(gkrellmTheme.surfaces.netLeds->image,
                 std::string("net/decal_net_leds.png"));
        CHECK_EQ(gkrellmTheme.surfaces.netLeds->frames, 4);
        CHECK(gkrellmTheme.surfaces.netLeds->frameAxis == FrameAxis::Vertical);
    }
    CHECK_EQ(gkrellmTheme.metrics.rxLedX, 2);
    CHECK_EQ(gkrellmTheme.metrics.rxLedY, 7);
    CHECK_EQ(gkrellmTheme.metrics.txLedX, -4);
    CHECK_EQ(gkrellmTheme.metrics.txLedY, 8);
    CHECK_EQ(gkrellmTheme.meter.trackOpacity, 0.0);
    CHECK_EQ(gkrellmTheme.assetDir,
             (themesDir() / "gkrellm-sample").lexically_normal().string());
    CHECK(std::filesystem::exists(themesDir() / "gkrellm-sample" / "bg_panel.png"));
    const std::filesystem::path credits = themesDir() / "gkrellm-sample" / "credits";
    for (const char *credit : {"README.md", "COPYING", "LICENSE.txt", "notes.txt"}) {
        CHECK(std::filesystem::exists(credits / credit));
        CHECK(readFile(credits / credit).find("credit for ") != std::string::npos);
    }
    CHECK(!std::filesystem::exists(credits / "BIG.txt"));
    CHECK(!std::filesystem::exists(credits / "readme-exec.txt"));
    // Alternatives are imported as separate selectable packs.
    CHECK(std::filesystem::exists(themesDir() / "gkrellm-sample-1" / "theme.toml"));
    CHECK(std::filesystem::exists(themesDir() / "gkrellm-sample-2" / "theme.toml"));
    const Theme gkrellmAlt1 = resolveTheme("gkrellm-sample-1");
    CHECK_EQ(gkrellmAlt1.green, std::string("#00ff00"));
    CHECK_EQ(gkrellmAlt1.amber, std::string("#0000ff"));
    // Unspecified alternative values inherit the base gkrellmrc.
    CHECK_EQ(gkrellmAlt1.label, std::string("#00aa55"));      // overridden in alt
    CHECK_EQ(gkrellmAlt1.foreground, std::string("#ffffff"));  // base StyleMeter
    CHECK_EQ(gkrellmAlt1.clock, std::string("#fedcba"));       // base clock
    CHECK_EQ(gkrellmAlt1.metrics.panelPadding, 2);            // base margins
    CHECK_EQ(gkrellmAlt1.metrics.rxLedX, 2);                   // base led pos
    CHECK_EQ(gkrellmAlt1.metrics.rxLedY, 7);
    CHECK(gkrellmAlt1.graph.gridTopBottom);
    CHECK_EQ(gkrellmAlt1.graph.inGridColor, std::string("#00aa00"));
    CHECK_EQ(gkrellmAlt1.graph.outGridColor, std::string("#bb0000"));
    CHECK(gkrellmAlt1.surfaces.chartIn.has_value());
    if (gkrellmAlt1.surfaces.chartIn)
        CHECK_EQ(gkrellmAlt1.surfaces.chartIn->image, std::string("data_in_1.png"));
    CHECK(gkrellmAlt1.surfaces.grid.has_value()); // base grid image inherited
    CHECK_EQ(gkrellmAlt1.assetDir,
             (themesDir() / "gkrellm-sample-1").lexically_normal().string());
    CHECK_EQ(gkrellmAlt1.author, std::string("Tester <t@example.com>"));

    // The width hint is only applied when the user accepts it.
    const int beforeWidth = window.doc().getInt("bar.thickness", 0);
    ThemeImportResult hinted = gkrellmImported;
    hinted.suggestedThickness = 137;
    hinted.allowScaling = false;
    if (themePage) {
        CHECK(!themePage->applyWidthHint(hinted, false));
        CHECK_EQ(window.doc().getInt("bar.thickness", 0), beforeWidth);
        CHECK_EQ(controller.config().bar.thickness, beforeWidth);
        CHECK(themePage->applyWidthHint(hinted, true));
        CHECK_EQ(window.doc().getInt("bar.thickness", 0), 137);
        CHECK_EQ(controller.config().bar.thickness, 137);
        // Restore the document so later checks do not inherit this fixture.
        window.doc().setInt("bar.thickness", beforeWidth);
        window.markDirty(QStringLiteral("bar.thickness"));
        window.applyNow();
    }
    // Missing alternative rc falls back to base.
    const Theme gkrellmAlt2 = resolveTheme("gkrellm-sample-2");
    CHECK_EQ(gkrellmAlt2.green, std::string("#123456"));

    // A collision asks for another name instead of overwriting.
    const ThemeImportResult gkrellmCollision = importGkrellmTheme(gkrellmSource.string());
    CHECK(!gkrellmCollision.ok);
    CHECK(gkrellmCollision.nameTaken);
    const ThemeImportResult gkrellmRetried =
        importGkrellmTheme(gkrellmSource.string(), std::string("gkrellm-copy"));
    CHECK(gkrellmRetried.ok);
    CHECK(std::filesystem::exists(themesDir() / "gkrellm-copy" / "theme.toml"));
    CHECK(!importGkrellmTheme(gkrellmSource.string(), std::string("bad/name")).ok);

    // A theme with no gkrellmrc still inherits gkrellm's base-theme text and
    // chart defaults (not xerotop's palette and not the built-in no-theme look).
    const std::filesystem::path gkrellmSparse = gkrellmRoot / "Sparse";
    std::filesystem::create_directories(gkrellmSparse, error);
    const ThemeImportResult sparseGkrellm = importGkrellmTheme(gkrellmSparse.string());
    CHECK(sparseGkrellm.ok);
    const Theme sparseGkrellmTheme = resolveTheme("sparse");
    CHECK_EQ(sparseGkrellmTheme.label, std::string("#ffffff"));
    CHECK_EQ(sparseGkrellmTheme.foreground, std::string("#ffeac4"));
    CHECK_EQ(sparseGkrellmTheme.muted, std::string("#f5deb3"));
    CHECK_EQ(sparseGkrellmTheme.clock, std::string("#ffeac4"));
    CHECK_EQ(sparseGkrellmTheme.green, std::string("#10d3d3"));
    CHECK_EQ(sparseGkrellmTheme.cyan, std::string("#10d3d3"));
    CHECK_EQ(sparseGkrellmTheme.amber, std::string("#f4ac4a"));
    CHECK_EQ(sparseGkrellmTheme.red, std::string("#f4ac4a"));
    CHECK_EQ(sparseGkrellmTheme.violet, std::string("#82bf8e"));
    CHECK_EQ(sparseGkrellmTheme.ledOn, std::string("#28d7d7"));
    CHECK_EQ(sparseGkrellmTheme.graph.fillOpacity, 1.0);
    CHECK(sparseGkrellmTheme.surfaces.hasAny());
    CHECK(sparseGkrellmTheme.surfaces.meterIndicator.has_value());
    CHECK(sparseGkrellm.notes.find("default gkrellm art:") != std::string::npos);
    CHECK(sparseGkrellm.caveats.empty());

    // A theme that opts out of scaling gets a caveat with its width hint.
    const std::filesystem::path noScale = gkrellmRoot / "NoScale";
    std::filesystem::create_directories(noScale, error);
    {
        std::ofstream out(noScale / "gkrellmrc", std::ios::trunc);
        out << "author = \"No Scale\"\nallow_scaling = false\n";
    }
    const ThemeImportResult noScaleImported = importGkrellmTheme(noScale.string());
    CHECK(noScaleImported.ok);
    CHECK(!noScaleImported.allowScaling);
    CHECK(noScaleImported.suggestedThickness.has_value());
    CHECK(noScaleImported.caveats.find("allow_scaling") != std::string::npos);
    CHECK_EQ(resolveTheme(noScaleImported.name).author, std::string("No Scale"));

    // Panel padding follows gkrellm's margin keys over its 1,1,2,2 base:
    // `margin` is the old left+right form, and each side can be set alone.
    CHECK_EQ(sparseGkrellmTheme.metrics.panelPadding, 2);
    const struct {
        const char *name;
        const char *rc;
        int padding;
    } marginCases[] = {
        {"margin-both", "StylePanel *.margin = 8\n", 5},
        {"margin-sides", "StylePanel *.left_margin = 9\nStylePanel *.right_margin = 9\n", 6},
        {"margin-ends", "StylePanel *.top_margin = 10\nStylePanel *.bottom_margin = 10\n", 6},
        {"margin-mixed", "StylePanel *.margins = 0,0,4,4\nStylePanel *.margin = 6\n", 5},
    };
    for (const auto &marginCase : marginCases) {
        const std::filesystem::path directory = gkrellmRoot / marginCase.name;
        std::filesystem::create_directories(directory, error);
        {
            std::ofstream out(directory / "gkrellmrc", std::ios::trunc);
            out << marginCase.rc;
        }
        CHECK(importGkrellmTheme(directory.string()).ok);
        CHECK_EQ(resolveTheme(marginCase.name).metrics.panelPadding, marginCase.padding);
    }

    // Panel art that is mostly see-through shows the desktop in gkrellm, so its
    // few visible pixels must not become the background behind the text.
    const std::filesystem::path glass = gkrellmRoot / "see-through";
    std::filesystem::create_directories(glass, error);
    {
        std::ofstream out(glass / "gkrellmrc", std::ios::trunc);
        out << "StylePanel *.transparency = 2\n";
        QImage art(8, 8, QImage::Format_ARGB32);
        art.fill(Qt::transparent);
        for (int x = 0; x < art.width(); ++x)
            art.setPixelColor(x, 0, Qt::white);
        CHECK(art.save(QString::fromStdString((glass / "bg_panel.png").string()), "PNG"));
    }
    CHECK(importGkrellmTheme(glass.string()).ok);
    const Theme glassTheme = resolveTheme("see-through");
    CHECK_EQ(glassTheme.background, defaultTheme().background);
    CHECK(glassTheme.surfaces.panel.has_value());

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
    CHECK(brokenGkrellm.notes.find("1 unparsed gkrellmrc line") != std::string::npos);
    CHECK(brokenGkrellm.notes.find("default gkrellm art:") != std::string::npos);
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

    // ---- gkrellm artwork --------------------------------------------------
    const auto writeArt = [&error](const std::filesystem::path &path, int width, int height,
                                   QRgb color) {
        std::filesystem::create_directories(path.parent_path(), error);
        QImage image(width, height, QImage::Format_ARGB32);
        image.fill(color);
        CHECK(image.save(QString::fromStdString(path.string()), "PNG"));
    };

    const std::filesystem::path gkrellmArt = gkrellmRoot / "Painted";
    std::filesystem::create_directories(gkrellmArt, error);
    {
        std::ofstream out(gkrellmArt / "gkrellmrc", std::ios::trunc);
        out << R"rc(chart_in_color = #00ff00
chart_out_color = #ff0000
frame_top_border = 1,2,3,4
frame_top_height = 3
frame_left_border = 2,2,2,2
frame_left_width = 5

StylePanel *.border = 1,1,1,1
StylePanel *.margins = 0,2,4,6
StyleMeter *.krell_depth = 65
StyleMeter *.krell_expand = bar-mode
)rc";
    }
    // Root art: the generic panel, the per-meter override, the chart and grid
    // sampling sources, four frame strips and one vertical krell sprite sheet.
    writeArt(gkrellmArt / "bg_panel.png", 8, 8, qRgb(0x11, 0x22, 0x33));
    writeArt(gkrellmArt / "bg_meter.png", 8, 8, qRgb(0x22, 0x44, 0x66));
    writeArt(gkrellmArt / "bg_chart.png", 8, 8, qRgba(0x44, 0x55, 0x66, 128));
    writeArt(gkrellmArt / "bg_grid.png", 4, 3, qRgb(0x77, 0x88, 0x99));
    writeArt(gkrellmArt / "frame_top.png", 8, 8, qRgb(0xaa, 0, 0));
    writeArt(gkrellmArt / "frame_bottom.png", 8, 8, qRgb(0, 0xaa, 0));
    writeArt(gkrellmArt / "frame_left.png", 8, 8, qRgb(0, 0, 0xaa));
    // gkrellm still ships XPM art; the resolver accepts it alongside PNG.
    {
        std::ofstream out(gkrellmArt / "frame_right.xpm", std::ios::trunc);
        out << "/* XPM */\n"
               "static char *frame[] = {\n"
               "\"4 4 2 1\",\n"
               "\"a c #aa0000\",\n"
               "\"b c #0000aa\",\n"
               "\"aabb\",\n"
               "\"abba\",\n"
               "\"bbaa\",\n"
               "\"baab\"};\n";
    }
    // A realistic krell sheet is tall (128x260) with a large depth; one frame
    // row is the meter height.
    writeArt(gkrellmArt / "krell_meter.png", 128, 260, qRgb(0xff, 0x88, 0));
    // The volume slider art must not displace the root meter krell.
    writeArt(gkrellmArt / "krell_slider.png", 6, 12, qRgb(0x88, 0x00, 0xff));
    // Per-monitor art: a chart panel, a meter panel, competing net/inet and
    // clock/host art, and a per-kind krell the single global surface collapses.
    writeArt(gkrellmArt / "cpu" / "bg_chart.png", 4, 4, qRgb(0x12, 0x34, 0x56));
    writeArt(gkrellmArt / "cpu" / "bg_panel.png", 8, 8, qRgb(0x65, 0x43, 0x21));
    writeArt(gkrellmArt / "mem" / "bg_meter.png", 8, 8, qRgb(0xab, 0xcd, 0xef));
    writeArt(gkrellmArt / "net" / "bg_panel.png", 8, 8, qRgb(0x11, 0x11, 0x11));
    writeArt(gkrellmArt / "inet" / "bg_panel.png", 8, 8, qRgb(0x22, 0x22, 0x22));
    writeArt(gkrellmArt / "host" / "bg_panel.png", 8, 8, qRgb(0x77, 0x77, 0x77));
    writeArt(gkrellmArt / "clock" / "bg_panel.png", 8, 8, qRgb(0x88, 0x88, 0x88));
    writeArt(gkrellmArt / "mail" / "krell.png", 4, 4, qRgb(0xfe, 0xdc, 0xba));
    // Unreferenced art must not be copied into the pack.
    writeArt(gkrellmArt / "unused.png", 2, 2, qRgb(1, 2, 3));

    const ThemeImportResult artImported = importGkrellmTheme(gkrellmArt.string());
    CHECK(artImported.ok);
    CHECK_EQ(artImported.name, std::string("painted"));
    CHECK(artImported.notes.find("per-kind chart art") != std::string::npos);
    CHECK(artImported.notes.find("per-kind krell art") != std::string::npos);
    CHECK(artImported.notes.find("panel krells") == std::string::npos);
    CHECK(artImported.notes.find("krell slider settings") == std::string::npos);
    CHECK(artImported.caveats.empty());

    const Theme artTheme = resolveTheme("painted");
    // bg_panel paints the bar, bg_chart the plot and bg_grid the grid; the
    // chart's half alpha survives as the graph background opacity.
    CHECK_EQ(artTheme.background, std::string("#112233"));
    CHECK_EQ(artTheme.graphBackground, std::string("#445566"));
    CHECK(artTheme.graphBackgroundOpacity > 0.49 && artTheme.graphBackgroundOpacity < 0.51);
    CHECK_EQ(artTheme.graph.gridColor, std::string("#778899"));
    CHECK_EQ(artTheme.graph.gridOpacity, 1.0);
    CHECK_EQ(artTheme.graph.fillOpacity, 1.0);
    CHECK_EQ(artTheme.metrics.chartGridLines, 4);
    // GKrellM scales the grid strip to at most two rows, even for a 3 px image.
    CHECK_EQ(artTheme.metrics.chartGridWidth, 2);
    CHECK(artTheme.surfaces.grid.has_value());
    if (artTheme.surfaces.grid)
        CHECK_EQ(artTheme.surfaces.grid->image, std::string("bg_grid.png"));
    // The strip is now a surface, so a source-owned image is copied too.
    CHECK(std::filesystem::exists(themesDir() / "painted" / "bg_grid.png"));
    CHECK_EQ(artTheme.metrics.panelPadding, 3);

    const auto panelSurface = artTheme.surfaces.panel;
    CHECK(panelSurface.has_value());
    if (panelSurface) {
        CHECK_EQ(panelSurface->image, std::string("bg_panel.png"));
        CHECK_EQ(panelSurface->sliceLeft, 1);
        CHECK_EQ(panelSurface->sliceRight, 1);
        CHECK_EQ(panelSurface->sliceTop, 1);
        CHECK_EQ(panelSurface->sliceBottom, 1);
    }

    // Chart art is global; the CPU chart art is reported as collapsed.
    const auto chartSurface = artTheme.surfaces.chart;
    CHECK(chartSurface.has_value());
    if (chartSurface) {
        CHECK_EQ(chartSurface->image, std::string("bg_chart.png"));
        CHECK(chartSurface->mode == SurfaceMode::NineSlice);
    }

    // Frame strips keep gkrellm's per-edge border and thickness overrides.
    CHECK(artTheme.surfaces.frameTop.has_value());
    if (artTheme.surfaces.frameTop) {
        CHECK_EQ(artTheme.surfaces.frameTop->image, std::string("frame_top.png"));
        CHECK_EQ(artTheme.surfaces.frameTop->sliceLeft, 1);
        CHECK_EQ(artTheme.surfaces.frameTop->sliceRight, 2);
        CHECK_EQ(artTheme.surfaces.frameTop->sliceTop, 3);
        CHECK_EQ(artTheme.surfaces.frameTop->sliceBottom, 4);
        CHECK_EQ(artTheme.surfaces.frameTop->thickness, 3);
    }
    CHECK(artTheme.surfaces.frameLeft.has_value());
    if (artTheme.surfaces.frameLeft) {
        CHECK_EQ(artTheme.surfaces.frameLeft->thickness, 5);
        CHECK_EQ(artTheme.surfaces.frameLeft->sliceLeft, 2);
    }
    CHECK(artTheme.surfaces.frameBottom.has_value());
    CHECK(artTheme.surfaces.frameBottom &&
          artTheme.surfaces.frameBottom->thickness == 0);
    CHECK(artTheme.surfaces.frameRight.has_value());
    if (artTheme.surfaces.frameRight)
        CHECK_EQ(artTheme.surfaces.frameRight->image, std::string("frame_right.xpm"));

    // Root krell_meter is meter-panel art, so it becomes per-kind meter
    // indicators. No chart-panel krell exists; the importer uses GKrellM's
    // built-in default panel krell for the global chart-panel indicator (more
    // faithful than borrowing volume-slider art).
    CHECK(artTheme.surfaces.meterIndicator.has_value());
    if (artTheme.surfaces.meterIndicator)
        CHECK_EQ(artTheme.surfaces.meterIndicator->image, std::string("krell_panel.png"));
    const auto memIndicator = artTheme.surfaces.meterIndicatorByKind.find("memory");
    CHECK(memIndicator != artTheme.surfaces.meterIndicatorByKind.end());
    if (memIndicator != artTheme.surfaces.meterIndicatorByKind.end()) {
        CHECK_EQ(memIndicator->second.image, std::string("krell_meter.png"));
        CHECK(memIndicator->second.mode == SurfaceMode::Stretch);
        CHECK(memIndicator->second.frameAxis == FrameAxis::Vertical);
        CHECK_EQ(memIndicator->second.frames, 65);
    }
    // Disk is a chart monitor; it uses the global chart-panel indicator, not a
    // meter-panel krell.
    CHECK(artTheme.surfaces.meterIndicatorByKind.find("disk")
          == artTheme.surfaces.meterIndicatorByKind.end());
    CHECK_EQ(artTheme.meter.trackOpacity, 0.0);

    // Meter monitors take bg_meter; net art beats inet, clock art beats host;
    // chart monitors take their own bg_panel. Only monitor art with a panel is
    // overridden.
    const auto meterPanel = artTheme.surfaces.panelByKind.find("memory");
    CHECK(meterPanel != artTheme.surfaces.panelByKind.end());
    if (meterPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(meterPanel->second.image, std::string("mem/bg_meter.png"));
    const auto cpuPanel = artTheme.surfaces.panelByKind.find("cpu");
    CHECK(cpuPanel != artTheme.surfaces.panelByKind.end());
    if (cpuPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(cpuPanel->second.image, std::string("cpu/bg_panel.png"));
    const auto netPanel = artTheme.surfaces.panelByKind.find("net");
    CHECK(netPanel != artTheme.surfaces.panelByKind.end());
    if (netPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(netPanel->second.image, std::string("net/bg_panel.png"));
    CHECK(artTheme.surfaces.panelByKind.find("inet") == artTheme.surfaces.panelByKind.end());
    const auto headerPanel = artTheme.surfaces.panelByKind.find("header");
    CHECK(headerPanel != artTheme.surfaces.panelByKind.end());
    if (headerPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(headerPanel->second.image, std::string("clock/bg_panel.png"));
    const auto sensorsPanel = artTheme.surfaces.panelByKind.find("sensors");
    CHECK(sensorsPanel != artTheme.surfaces.panelByKind.end());
    if (sensorsPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(sensorsPanel->second.image, std::string("bg_meter.png"));
    const auto topPanel = artTheme.surfaces.panelByKind.find("top");
    CHECK(topPanel != artTheme.surfaces.panelByKind.end());
    if (topPanel != artTheme.surfaces.panelByKind.end())
        CHECK_EQ(topPanel->second.image, std::string("bg_panel.png"));

    // Referenced assets are copied with their subdirectories; unused art stays
    // behind.
    const std::filesystem::path artPack = themesDir() / "painted";
    CHECK(std::filesystem::exists(artPack / "bg_panel.png"));
    CHECK(std::filesystem::exists(artPack / "bg_chart.png"));
    CHECK(std::filesystem::exists(artPack / "frame_right.xpm"));
    CHECK(std::filesystem::exists(artPack / "krell_meter.png"));
    CHECK(std::filesystem::exists(artPack / "cpu" / "bg_panel.png"));
    CHECK(std::filesystem::exists(artPack / "mem" / "bg_meter.png"));
    CHECK(!std::filesystem::exists(artPack / "unused.png"));

    // As gkrellm draws it: transparency 2 keeps the art wherever its own alpha
    // is opaque, so it stays at full opacity; any other non-zero value shows the
    // desktop through the whole area.
    const std::filesystem::path gkrellmFaded = gkrellmRoot / "Faded";
    std::filesystem::create_directories(gkrellmFaded, error);
    {
        std::ofstream out(gkrellmFaded / "gkrellmrc", std::ios::trunc);
        out << R"rc(StylePanel *.border = 1,1,1,1
StylePanel *.transparency = 2
StyleChart *.transparency = 1
StyleMeter mem.transparency = 3
)rc";
    }
    writeArt(gkrellmFaded / "bg_panel.png", 8, 8, qRgb(0x33, 0x33, 0x33));
    writeArt(gkrellmFaded / "bg_chart.png", 8, 8, qRgb(0x44, 0x44, 0x44));
    std::filesystem::create_directories(gkrellmFaded / "mem", error);
    writeArt(gkrellmFaded / "mem" / "bg_meter.png", 8, 8, qRgb(0x55, 0x55, 0x55));
    const ThemeImportResult fadedImported = importGkrellmTheme(gkrellmFaded.string());
    CHECK(fadedImported.ok);
    CHECK(fadedImported.caveats.empty());
    const Theme fadedTheme = resolveTheme("faded");
    CHECK(fadedTheme.surfaces.panel.has_value());
    if (fadedTheme.surfaces.panel)
        CHECK_EQ(fadedTheme.surfaces.panel->opacity, 1.0);
    CHECK(!fadedTheme.surfaces.chart);
    CHECK(fadedTheme.surfaces.panelByKind.count("memory") == 0);

    // An image that cannot be decoded fails the import and leaves no pack.
    const std::filesystem::path gkrellmBrokenArt = gkrellmRoot / "Broken Art";
    std::filesystem::create_directories(gkrellmBrokenArt, error);
    {
        std::ofstream out(gkrellmBrokenArt / "bg_panel.png", std::ios::binary | std::ios::trunc);
        out << "not an image";
    }
    const ThemeImportResult brokenArt = importGkrellmTheme(gkrellmBrokenArt.string());
    CHECK(!brokenArt.ok);
    CHECK(brokenArt.error.find("cannot decode image") != std::string::npos);
    CHECK(!std::filesystem::exists(themesDir() / "broken-art"));

    // A symlink that resolves outside the theme is refused before it is read,
    // and the partial pack is removed.
    const std::filesystem::path gkrellmEscape = gkrellmRoot / "Escape";
    std::filesystem::create_directories(gkrellmEscape, error);
    const std::filesystem::path outsideArt = root / "outside.png";
    writeArt(outsideArt, 2, 2, qRgb(9, 9, 9));
    std::error_code linkError;
    std::filesystem::create_symlink(outsideArt, gkrellmEscape / "bg_panel.png", linkError);
    CHECK(!linkError);
    const ThemeImportResult escapedArt = importGkrellmTheme(gkrellmEscape.string());
    CHECK(!escapedArt.ok);
    CHECK(escapedArt.error.find("escapes the theme directory") != std::string::npos);
    CHECK(!std::filesystem::exists(themesDir() / "escape"));

    // Without a meter/panel krell, the GKrellM built-in panel krell drives the
    // global bar; krell_slider stays in the volume panel's own style.
    const std::filesystem::path gkrellmSlider = gkrellmRoot / "Slider";
    std::filesystem::create_directories(gkrellmSlider, error);
    {
        std::ofstream out(gkrellmSlider / "gkrellmrc", std::ios::trunc);
        out << "krell_slider_depth = 3\nkrell_slider_expand = left-scaled\n";
    }
    writeArt(gkrellmSlider / "krell_slider.png", 6, 12, qRgb(0x88, 0x00, 0xff));
    const ThemeImportResult sliderImported = importGkrellmTheme(gkrellmSlider.string());
    CHECK(sliderImported.ok);
    const Theme sliderTheme = resolveTheme("slider");
    CHECK(sliderTheme.surfaces.meterIndicator.has_value());
    if (sliderTheme.surfaces.meterIndicator) {
        CHECK_EQ(sliderTheme.surfaces.meterIndicator->image,
                 std::string("krell_panel.png"));
        CHECK_EQ(sliderTheme.surfaces.meterIndicator->frames, 4);
    }
    CHECK(sliderTheme.meter.style == MeterStyle::Slider);
    CHECK_EQ(sliderTheme.metrics.meterHeight, 6);
    const auto sliderVolume = sliderTheme.surfaces.meterIndicatorByKind.find("volume");
    CHECK(sliderVolume != sliderTheme.surfaces.meterIndicatorByKind.end());
    if (sliderVolume != sliderTheme.surfaces.meterIndicatorByKind.end()) {
        CHECK_EQ(sliderVolume->second.image, std::string("krell_slider.png"));
        CHECK_EQ(sliderVolume->second.frames, 3);
    }

    // A meter krell with no expand setting defaults to the slider/notch style.
    // With only krell_meter art present it is imported as per-kind meter art, and
    // the global chart-panel indicator falls back to gkrellm's default panel krell.
    const std::filesystem::path gkrellmDefaultExpand = gkrellmRoot / "Default Expand";
    std::filesystem::create_directories(gkrellmDefaultExpand, error);
    {
        std::ofstream out(gkrellmDefaultExpand / "gkrellmrc", std::ios::trunc);
        out << "StyleMeter *.krell_depth = 2\n";
    }
    writeArt(gkrellmDefaultExpand / "krell_meter.png", 6, 8, qRgb(0x00, 0x88, 0xff));
    const ThemeImportResult defaultExpandImported =
        importGkrellmTheme(gkrellmDefaultExpand.string());
    CHECK(defaultExpandImported.ok);
    const Theme defaultExpandTheme = resolveTheme("default-expand");
    CHECK(defaultExpandTheme.meter.style == MeterStyle::Slider);
    CHECK(defaultExpandTheme.surfaces.meterIndicator.has_value());
    if (defaultExpandTheme.surfaces.meterIndicator) {
        CHECK_EQ(defaultExpandTheme.surfaces.meterIndicator->image,
                 std::string("krell_panel.png"));
        CHECK_EQ(defaultExpandTheme.surfaces.meterIndicator->frames, 4);
        CHECK(defaultExpandTheme.surfaces.meterIndicator->frameAxis == FrameAxis::Vertical);
        CHECK_EQ(defaultExpandTheme.metrics.meterHeight, 6);
    }
    const auto defaultMem = defaultExpandTheme.surfaces.meterIndicatorByKind.find("memory");
    CHECK(defaultMem != defaultExpandTheme.surfaces.meterIndicatorByKind.end());
    if (defaultMem != defaultExpandTheme.surfaces.meterIndicatorByKind.end())
        CHECK_EQ(defaultMem->second.frames, 2);

    // A GTKStep-like theme: only krell_meter.png exists (no krell_panel, no
    // cpu/krell). Meter panels get the per-kind meter indicator; the global
    // chart-panel indicator falls back to gkrellm's built-in default panel krell.
    const std::filesystem::path gkrellmMeterOnly = gkrellmRoot / "Meter Only";
    std::filesystem::create_directories(gkrellmMeterOnly, error);
    writeArt(gkrellmMeterOnly / "krell_meter.png", 15, 12, qRgb(0xaa, 0xaa, 0xaa));
    const ThemeImportResult meterOnlyImported = importGkrellmTheme(gkrellmMeterOnly.string());
    CHECK(meterOnlyImported.ok);
    CHECK(std::filesystem::exists(themesDir() / "meter-only" / "krell_panel.png"));
    const Theme meterOnly = resolveTheme("meter-only");
    CHECK(meterOnly.surfaces.meterIndicator.has_value());
    if (meterOnly.surfaces.meterIndicator) {
        CHECK_EQ(meterOnly.surfaces.meterIndicator->image,
                 std::string("krell_panel.png"));
        CHECK_EQ(meterOnly.surfaces.meterIndicator->frames, 4);
        CHECK(meterOnly.surfaces.meterIndicator->frameAxis == FrameAxis::Vertical);
        CHECK_EQ(meterOnly.metrics.meterHeight, 6);
    }
    const auto meterOnlyMem = meterOnly.surfaces.meterIndicatorByKind.find("memory");
    CHECK(meterOnlyMem != meterOnly.surfaces.meterIndicatorByKind.end());
    if (meterOnlyMem != meterOnly.surfaces.meterIndicatorByKind.end())
        CHECK_EQ(meterOnlyMem->second.image, std::string("krell_meter.png"));

    // A root krell_panel wins for the global chart-panel indicator (and does not
    // become the meter-panel default).
    const std::filesystem::path gkrellmPanelKrell = gkrellmRoot / "Panel Krell";
    std::filesystem::create_directories(gkrellmPanelKrell, error);
    writeArt(gkrellmPanelKrell / "krell_meter.png", 15, 12, qRgb(0xaa, 0xaa, 0xaa));
    writeArt(gkrellmPanelKrell / "krell_panel.png", 5, 20, qRgb(0x00, 0xff, 0x00));
    const ThemeImportResult panelKrellImported = importGkrellmTheme(gkrellmPanelKrell.string());
    CHECK(panelKrellImported.ok);
    const Theme panelKrell = resolveTheme("panel-krell");
    CHECK(panelKrell.surfaces.meterIndicator.has_value());
    if (panelKrell.surfaces.meterIndicator)
        CHECK_EQ(panelKrell.surfaces.meterIndicator->image, std::string("krell_panel.png"));
    const auto panelKrellMem = panelKrell.surfaces.meterIndicatorByKind.find("memory");
    CHECK(panelKrellMem != panelKrell.surfaces.meterIndicatorByKind.end());
    if (panelKrellMem != panelKrell.surfaces.meterIndicatorByKind.end())
        CHECK_EQ(panelKrellMem->second.image, std::string("krell_meter.png"));

    // No chart scalars but textured data images: sample the data textures for
    // graph colours (closer than gkrellm's cyan base default) and keep the base
    // default for the side that has no texture. Import the textures as chart
    // fill surfaces so the graph can render them.
    const std::filesystem::path gkrellmData = gkrellmRoot / "Data Textured";
    std::filesystem::create_directories(gkrellmData, error);
    writeArt(gkrellmData / "data_in.png", 8, 4, qRgb(0x3d, 0xae, 0xe6));
    const ThemeImportResult dataImported = importGkrellmTheme(gkrellmData.string());
    CHECK(dataImported.ok);
    const Theme dataTheme = resolveTheme("data-textured");
    CHECK_EQ(dataTheme.green, std::string("#3daee6"));
    CHECK_EQ(dataTheme.cyan, std::string("#3daee6"));
    // No data_out texture and no scalar -> gkrellm base out colour.
    CHECK_EQ(dataTheme.amber, std::string("#f4ac4a"));
    CHECK_EQ(dataTheme.red, std::string("#f4ac4a"));
    CHECK_EQ(dataTheme.graph.fillOpacity, 1.0);
    CHECK(dataTheme.surfaces.chartIn.has_value());
    CHECK(!dataTheme.surfaces.chartOut.has_value());
    if (dataTheme.surfaces.chartIn) {
        CHECK_EQ(dataTheme.surfaces.chartIn->image, std::string("data_in.png"));
        CHECK(std::filesystem::exists(
            std::filesystem::path(dataTheme.assetDir) / "data_in.png"));
    }

    // CPU nice colour comes from the old set_string hook (or cpu/nice art) and
    // lands on violet; a nice-grid detail is reported because there is no safe
    // per-series grid target. Unrelated set_* hooks are ignored, not parsed as
    // noise.
    const std::filesystem::path niceScalar = gkrellmRoot / "Nice Scalar";
    std::filesystem::create_directories(niceScalar, error);
    {
        std::ofstream out(niceScalar / "gkrellmrc", std::ios::trunc);
        out << R"rc(chart_in_color = #00ff00
chart_out_color = #ff0000
set_string cpu_nice_color "#123456"
set_string cpu_nice_grid_color "#654321"
set_integer unrelated_plugin_hook 7
)rc";
    }
    const ThemeImportResult niceScalarImported = importGkrellmTheme(niceScalar.string());
    CHECK(niceScalarImported.ok);
    CHECK(niceScalarImported.notes.find("nice grid colours") != std::string::npos);
    CHECK(niceScalarImported.notes.find("unparsed gkrellmrc line") == std::string::npos);
    const Theme niceScalarTheme = resolveTheme("nice-scalar");
    CHECK_EQ(niceScalarTheme.violet, std::string("#123456"));

    const std::filesystem::path niceArt = gkrellmRoot / "Nice Art";
    std::filesystem::create_directories(niceArt, error);
    {
        std::ofstream out(niceArt / "gkrellmrc", std::ios::trunc);
        out << "chart_in_color = #00ff00\nchart_out_color = #ff0000\n"
               "set_string cpu_nice_color \"#ff0000\"\n";
    }
    writeArt(niceArt / "cpu" / "nice.png", 4, 4, qRgb(0x11, 0x22, 0x33));
    const ThemeImportResult niceArtImported = importGkrellmTheme(niceArt.string());
    CHECK(niceArtImported.ok);
    CHECK(niceArtImported.notes.find("nice grid colours") == std::string::npos);
    CHECK_EQ(resolveTheme("nice-art").violet, std::string("#112233"));

    // 0.x scalar colours are fallbacks only: they fill roles the theme leaves
    // to GKrellM's base Style* table, and never override a written Style* line.
    const std::filesystem::path legacyColors = gkrellmRoot / "Legacy Colors";
    std::filesystem::create_directories(legacyColors, error);
    {
        std::ofstream out(legacyColors / "gkrellmrc", std::ios::trunc);
        out << R"rc(label_color = #111111
meter_color = #222222
alt1_color = #333333
time_color = #444444
label_draw_effect = shadow
label_shadow_color = #555555
time_draw_effect = shadow
time_shadow_color = #666666
)rc";
    }
    const ThemeImportResult legacyImported = importGkrellmTheme(legacyColors.string());
    CHECK(legacyImported.ok);
    const Theme legacyTheme = resolveTheme("legacy-colors");
    CHECK_EQ(legacyTheme.label, std::string("#111111"));
    CHECK_EQ(legacyTheme.foreground, std::string("#222222"));
    CHECK_EQ(legacyTheme.muted, std::string("#333333"));
    CHECK_EQ(legacyTheme.clock, std::string("#444444"));
    CHECK_EQ(legacyTheme.textShadows.at("label").color, std::string("#555555"));
    CHECK_EQ(legacyTheme.textShadows.at("clock").color, std::string("#666666"));
    // The base meter shadow is untouched because this theme supplies no 0.x
    // meter_draw_effect / meter_shadow_color pair.
    CHECK_EQ(legacyTheme.textShadows.at("value").color, std::string("#000000"));

    const std::filesystem::path legacyOverridden = gkrellmRoot / "Legacy Overridden";
    std::filesystem::create_directories(legacyOverridden, error);
    {
        std::ofstream out(legacyOverridden / "gkrellmrc", std::ios::trunc);
        out << "label_color = #111111\n"
               "StylePanel *.textcolor = #abcdef #000000 none\n";
    }
    CHECK(importGkrellmTheme(legacyOverridden.string()).ok);
    CHECK_EQ(resolveTheme("legacy-overridden").label, std::string("#abcdef"));

    // A chart-only label position wins over GKrellM's base panel value, which
    // would otherwise mask the theme's choice.
    const std::filesystem::path chartLabel = gkrellmRoot / "Chart Label";
    std::filesystem::create_directories(chartLabel, error);
    {
        std::ofstream out(chartLabel / "gkrellmrc", std::ios::trunc);
        out << "StyleChart *.label_position = 0\n";
    }
    CHECK(importGkrellmTheme(chartLabel.string()).ok);
    CHECK_EQ(resolveTheme("chart-label").headingPosition, 0);

    // Backup rc files and backup image artifacts are inactive and must not
    // create "not imported" notes.
    const std::filesystem::path backupRc = gkrellmRoot / "Backup Rc";
    std::filesystem::create_directories(backupRc, error);
    {
        std::ofstream out(backupRc / "gkrellmrc", std::ios::trunc);
        out << "\n";
        std::ofstream old(backupRc / "gkrellmrc.old", std::ios::trunc);
        old << "chart_width_min = 40\nStylePanel cpu.label_position = 0\n"
               "krell_slider_x_hot = 1\n";
        std::ofstream tilde(backupRc / "gkrellmrc~", std::ios::trunc);
        tilde << "chart_text_no_fill true\n";
        std::ofstream image(backupRc / "data_in.png.old", std::ios::binary | std::ios::trunc);
        image << "unused";
        std::ofstream decal(backupRc / "decal_misc.png.old", std::ios::binary | std::ios::trunc);
        decal << "unused";
    }
    const ThemeImportResult backupImported = importGkrellmTheme(backupRc.string());
    CHECK(backupImported.ok);
    CHECK(backupImported.notes.find("chart width limits") == std::string::npos);
    CHECK(backupImported.notes.find("krell placement") == std::string::npos);
    CHECK(backupImported.notes.find("per-monitor label placement") == std::string::npos);
    CHECK(backupImported.notes.find("unreadable data textures") == std::string::npos);
    CHECK(backupImported.notes.find("decals") == std::string::npos);

    const std::filesystem::path widthNotes = gkrellmRoot / "Width Notes";
    std::filesystem::create_directories(widthNotes, error);
    {
        std::ofstream out(widthNotes / "gkrellmrc", std::ios::trunc);
        out << "chart_width_min = 40\nchart_width_max = 80\nchart_text_no_fill true\n"
               "StyleMeter *.krell_expand = bar-mode-scaled\n";
    }
    const ThemeImportResult widthImported = importGkrellmTheme(widthNotes.string());
    CHECK(widthImported.ok);
    CHECK(widthImported.notes.find("chart width limits and text fill") != std::string::npos);
    CHECK(widthImported.notes.find("krell slider layout") == std::string::npos);

    const std::filesystem::path expandNotes = gkrellmRoot / "Expand Notes";
    std::filesystem::create_directories(expandNotes, error);
    {
        std::ofstream out(expandNotes / "gkrellmrc", std::ios::trunc);
        out << "StylePanel *.krell_expand = custom\n";
    }
    const ThemeImportResult expandImported = importGkrellmTheme(expandNotes.string());
    CHECK(expandImported.ok);
    CHECK(expandImported.notes.find("krell slider layout") != std::string::npos);

    // ---- floating placement ----------------------------------------------
    // An Apply that docks or floats the bar must persist that placement on its
    // own; a later restart must not fall back to the old flag. No Save() and
    // no direct saveBarPlacement() call here.
    window.doc().setBool("bar.floating", true);
    window.doc().setInt("bar.x", 77);
    window.doc().setInt("bar.y", 33);
    for (const char *path : {"bar.floating", "bar.x", "bar.y"})
        window.markDirty(QString::fromUtf8(path));
    window.applyNow();
    CHECK(controller.config().bar.floating);
    CHECK_EQ(controller.config().bar.x, 77);
    CHECK_EQ(controller.config().bar.y, 33);
    const std::string appliedPlacement = readFile(configPath());
    CHECK(appliedPlacement.find("floating = true") != std::string::npos);
    CHECK(appliedPlacement.find("x = 77") != std::string::npos);
    CHECK(appliedPlacement.find("y = 33") != std::string::npos);

    // An unrelated live apply must not churn the config or its backup: only
    // placement changes need to reach disk here.
    const std::string appliedBackup = readFile(backupPath());
    window.doc().setInt("bar.thickness", 44);
    window.markDirty(QStringLiteral("bar.thickness"));
    window.applyNow();
    CHECK_EQ(controller.config().bar.thickness, 44);
    CHECK_EQ(readFile(configPath()), appliedPlacement);
    CHECK_EQ(readFile(backupPath()), appliedBackup);

    auto *general = window.findChild<GeneralPage *>();
    CHECK(general != nullptr);
    auto *floatingBox =
        general ? general->findChild<QCheckBox *>(QStringLiteral("bar.floating")) : nullptr;
    auto *freeX = general ? general->findChild<QSpinBox *>(QStringLiteral("bar.x")) : nullptr;
    auto *freeY = general ? general->findChild<QSpinBox *>(QStringLiteral("bar.y")) : nullptr;
    CHECK(floatingBox && floatingBox->isChecked());
    CHECK(freeX && freeX->isEnabled() && freeX->value() == 77);
    CHECK(freeY && freeY->isEnabled() && freeY->value() == 33);

    // Turning free mode off persists the dock and disables the position fields.
    if (floatingBox) {
        floatingBox->setChecked(false);
        window.applyNow();
        CHECK(!controller.config().bar.floating);
        CHECK(freeX && !freeX->isEnabled());
        CHECK(freeY && !freeY->isEnabled());
        CHECK(readFile(configPath()).find("floating = false") != std::string::npos);
    }

    // The bar can still own its placement: once it writes a drag, Prefs rebases
    // those keys and a later Save adopts the file instead of warning.
    Config floating = controller.config();
    floating.bar.floating = true;
    floating.bar.x = 77;
    floating.bar.y = 33;
    CHECK(controller.apply(std::move(floating), controller.theme()).ok);
    CHECK_EQ(window.doc().getBool("bar.floating", false), true);
    CHECK_EQ(window.doc().getInt("bar.x", 0), 77);
    CHECK_EQ(window.doc().getInt("bar.y", 0), 33);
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

    // ---- built-in GKrellM default theme import --------------------------
    {
        const ThemeImportResult builtin = importBuiltinGkrellmDefaultTheme();
        CHECK(builtin.ok);
        CHECK_EQ(builtin.name, std::string("gkrellmdefault"));
        CHECK(builtin.allowScaling);
        CHECK(builtin.suggestedThickness.has_value());
        // GKrellM draws its default theme 112 px wide under Xvfb.
        if (builtin.suggestedThickness)
            CHECK(std::abs(*builtin.suggestedThickness - 112) <= 2);
        CHECK(builtin.notes.find("author dropped") == std::string::npos);
        CHECK(builtin.notes.find("default gkrellm art:") == std::string::npos);
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault" / "theme.toml"));
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault" / "gkrellmrc"));
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault" / "frame_top.png"));
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault" / "bg_panel.png"));
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault" / ".xerotop-builtin-version"));
        CHECK_EQ(readBuiltinGkrellmPackVersion(themesDir() / "gkrellmdefault"), kBuiltinGkrellmPackVersion);
        const Theme t = resolveTheme("gkrellmdefault");
        CHECK_EQ(t.author, std::string("Bill Wilson - Default theme reference example"));
        CHECK(t.surfaces.hasAny());
        CHECK(t.surfaces.frameTop.has_value());
        CHECK(t.surfaces.netLeds.has_value());
        if (t.surfaces.netLeds)
            CHECK_EQ(t.surfaces.netLeds->image, std::string("net/decal_net_leds.png"));
        CHECK_EQ(t.metrics.rxLedX, 2);
        CHECK_EQ(t.metrics.txLedX, -2);
        // alternatives from default gkrellmrc_1.._5
        CHECK(std::filesystem::exists(themesDir() / "gkrellmdefault-1" / "theme.toml"));

        // Stale built-in packs are refreshed by ensure; user config themes win.
        const std::filesystem::path stale = root / "data" / "xerotop-qt" / "themes";
        std::filesystem::create_directories(stale, error);
        {
            const ThemeImportResult first = ensureBuiltinGkrellmDefaultTheme(stale);
            CHECK(first.ok);
        }
        {
            std::ofstream stamp(stale / "gkrellmdefault" / ".xerotop-builtin-version", std::ios::trunc);
            stamp << "1\n";
        }
        {
            const ThemeImportResult refreshed = ensureBuiltinGkrellmDefaultTheme(stale);
            CHECK(refreshed.ok);
            CHECK_EQ(readBuiltinGkrellmPackVersion(stale / "gkrellmdefault"), kBuiltinGkrellmPackVersion);
        }
        {
            std::filesystem::path configPack = themesDir() / "gkrellmdefault";
            std::filesystem::create_directories(configPack, error);
            {
                std::ofstream stamp(configPack / ".xerotop-builtin-version", std::ios::trunc);
                stamp << "1\n";
            }
            const ThemeImportResult untouched = ensureBuiltinGkrellmDefaultTheme(stale);
            CHECK(untouched.ok);
            // Data-dir refresh must not touch a user's config-dir theme.
            CHECK_EQ(readBuiltinGkrellmPackVersion(configPack), 1);
        }
    }

    // Sensor meter heuristic: when sensors have no own krell, reuse mem/krell.
    {
        const std::filesystem::path sensorHeur = gkrellmRoot / "Sensor Heur";
        std::filesystem::create_directories(sensorHeur / "mem", error);
        {
            std::ofstream out(sensorHeur / "gkrellmrc", std::ios::trunc);
            out << "StyleMeter mem.krell_depth = 7\n";
        }
        writeArt(sensorHeur / "mem" / "krell.png", 10, 14, qRgb(0x11, 0x22, 0x33));
        const ThemeImportResult r = importGkrellmTheme(sensorHeur.string());
        CHECK(r.ok);
        const Theme t = resolveTheme("sensor-heur");
        // The built-in decal still applies when a theme omits its own LEDs.
        CHECK(t.surfaces.netLeds.has_value());
        if (t.surfaces.netLeds)
            CHECK_EQ(t.surfaces.netLeds->image, std::string("net/decal_net_leds.png"));
        CHECK_EQ(t.metrics.rxLedX, 3);
        CHECK_EQ(t.metrics.txLedX, -3);
        const auto mem = t.surfaces.meterIndicatorByKind.find("memory");
        const auto sens = t.surfaces.meterIndicatorByKind.find("sensors");
        CHECK(mem != t.surfaces.meterIndicatorByKind.end());
        CHECK(sens != t.surfaces.meterIndicatorByKind.end());
        if (mem != t.surfaces.meterIndicatorByKind.end() && sens != t.surfaces.meterIndicatorByKind.end()) {
            CHECK_EQ(mem->second.image, std::string("mem/krell.png"));
            CHECK_EQ(sens->second.image, std::string("mem/krell.png"));
            CHECK_EQ(sens->second.frames, 7);
        }
    }
    // Sensors keep their own krell when present.
    {
        const std::filesystem::path sensorOwn = gkrellmRoot / "Sensor Own";
        std::filesystem::create_directories(sensorOwn / "mem", error);
        std::filesystem::create_directories(sensorOwn / "sensors", error);
        writeArt(sensorOwn / "mem" / "krell.png", 10, 14, qRgb(0x11, 0x22, 0x33));
        writeArt(sensorOwn / "sensors" / "krell.png", 10, 10, qRgb(0x44, 0x55, 0x66));
        const ThemeImportResult r = importGkrellmTheme(sensorOwn.string());
        CHECK(r.ok);
        const Theme t = resolveTheme("sensor-own");
        const auto sens = t.surfaces.meterIndicatorByKind.find("sensors");
        CHECK(sens != t.surfaces.meterIndicatorByKind.end());
        if (sens != t.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(sens->second.image, std::string("sensors/krell.png"));
    }

    // ---- GKrellM base-art and list-head fallbacks ------------------------
    {
        // An empty theme inherits GKrellM's compiled-in base art, not the
        // default theme's extra decorations or its gkrellmrc.
        const std::filesystem::path source = gkrellmRoot / "Base Fallback";
        std::filesystem::create_directories(source, error);
        const ThemeImportResult imported = importGkrellmTheme(source.string());
        CHECK(imported.ok);
        const std::filesystem::path pack = themesDir() / "base-fallback";
        for (const char *relative : {"frame_top.png", "frame_bottom.png", "frame_left.png",
                                     "frame_right.png", "bg_chart.png", "bg_grid.png",
                                     "bg_panel.png", "bg_meter.png", "krell_panel.png",
                                     "krell_meter.png", "krell_slider.png",
                                     "mail/krell_mail.png", "net/decal_net_leds.png"}) {
            if (!std::filesystem::exists(pack / relative))
                std::cerr << "missing base fallback: " << relative << '\n';
            CHECK(std::filesystem::exists(pack / relative));
        }
        for (const char *relative : {"data_in.png", "bg_separator.png", "button_panel_in.png",
                                     "spacer_top.png", "cap_top.png", "gkrellmrc",
                                     "mem/bg_panel.png", "clock/bg_panel.png",
                                     "fs/bg_panel.png", "cal/bg_panel.png",
                                     "cpu/nice.png", "timer/decal_timer_button.png"}) {
            CHECK(!std::filesystem::exists(pack / relative));
        }
        CHECK(imported.notes.find("default gkrellm art:") != std::string::npos);
        const Theme theme = resolveTheme("base-fallback");
        CHECK(theme.surfaces.panel.has_value());
        CHECK(theme.surfaces.chart.has_value());
        CHECK(theme.surfaces.grid.has_value());
        for (const char *kind : {"cpu", "top", "disk", "net"}) {
            const auto panel = theme.surfaces.panelByKind.find(kind);
            CHECK(panel != theme.surfaces.panelByKind.end());
            if (panel != theme.surfaces.panelByKind.end())
                CHECK_EQ(panel->second.image, std::string("bg_panel.png"));
        }
        CHECK(theme.surfaces.meterIndicator.has_value());
        if (theme.surfaces.meterIndicator)
            CHECK_EQ(theme.surfaces.meterIndicator->image, std::string("krell_panel.png"));
        const auto memory = theme.surfaces.meterIndicatorByKind.find("memory");
        CHECK(memory != theme.surfaces.meterIndicatorByKind.end());
        if (memory != theme.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(memory->second.image, std::string("krell_meter.png"));
        const auto mail = theme.surfaces.meterIndicatorByKind.find("mail");
        CHECK(mail != theme.surfaces.meterIndicatorByKind.end());
        if (mail != theme.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(mail->second.image, std::string("mail/krell_mail.png"));
        const auto volume = theme.surfaces.meterIndicatorByKind.find("volume");
        CHECK(volume != theme.surfaces.meterIndicatorByKind.end());
        if (volume != theme.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(volume->second.image, std::string("krell_slider.png"));
        CHECK(theme.surfaces.netLeds.has_value());
        // Sampling must follow the copied fallback art, not the absent source.
        const ThemeImportResult reference = importBuiltinGkrellmDefaultTheme("gkrellm-base-reference");
        CHECK(reference.ok);
        const Theme referenceTheme = resolveTheme("gkrellm-base-reference");
        CHECK_EQ(theme.background, referenceTheme.background);
        CHECK_EQ(theme.graphBackground, referenceTheme.graphBackground);
        CHECK_EQ(theme.graph.gridColor, referenceTheme.graph.gridColor);
    }

    {
        // A theme carrying every mapped image wins over all compiled-in art.
        const std::filesystem::path source = gkrellmRoot / "Own Art";
        std::filesystem::create_directories(source / "mail", error);
        std::filesystem::create_directories(source / "net", error);
        {
            std::ofstream out(source / "gkrellmrc", std::ios::trunc);
            out << "StyleMeter *.krell_depth = 2\n";
        }
        for (const char *name : {"bg_chart.png", "bg_grid.png", "bg_panel.png", "bg_meter.png",
                                 "frame_top.png", "frame_bottom.png", "frame_left.png",
                                 "frame_right.png", "krell_panel.png", "krell_meter.png",
                                 "krell_slider.png"}) {
            writeArt(source / name, 8, 8, qRgb(0x10, 0x20, 0x30));
        }
        writeArt(source / "mail" / "krell_mail.png", 8, 8, qRgb(0x11, 0x22, 0x33));
        writeArt(source / "net" / "decal_net_leds.png", 2, 12, qRgb(0x44, 0x55, 0x66));
        const ThemeImportResult imported = importGkrellmTheme(source.string());
        CHECK(imported.ok);
        CHECK(imported.notes.find("default gkrellm art:") == std::string::npos);
        const Theme theme = resolveTheme("own-art");
        CHECK_EQ(theme.background, std::string("#102030"));
        CHECK_EQ(theme.graphBackground, std::string("#102030"));
        CHECK(theme.surfaces.meterIndicator.has_value());
        if (theme.surfaces.meterIndicator)
            CHECK_EQ(theme.surfaces.meterIndicator->image, std::string("krell_panel.png"));
        const auto mail = theme.surfaces.meterIndicatorByKind.find("mail");
        CHECK(mail != theme.surfaces.meterIndicatorByKind.end());
        if (mail != theme.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(mail->second.image, std::string("mail/krell_mail.png"));
        CHECK(theme.surfaces.netLeds.has_value());
        if (theme.surfaces.netLeds)
            CHECK_EQ(theme.surfaces.netLeds->image, std::string("net/decal_net_leds.png"));
    }

    {
        // Per-monitor art beats the root list head for the global CPU krell.
        const std::filesystem::path source = gkrellmRoot / "CPU Krell";
        std::filesystem::create_directories(source / "cpu", error);
        writeArt(source / "krell_panel.png", 5, 20, qRgb(0, 0xff, 0));
        writeArt(source / "cpu" / "krell.png", 5, 20, qRgb(0xff, 0, 0));
        const ThemeImportResult imported = importGkrellmTheme(source.string());
        CHECK(imported.ok);
        const Theme theme = resolveTheme("cpu-krell");
        CHECK(theme.surfaces.meterIndicator.has_value());
        if (theme.surfaces.meterIndicator)
            CHECK_EQ(theme.surfaces.meterIndicator->image, std::string("cpu/krell.png"));
        // The unused root krell_panel is not copied; other meter kinds still
        // inherit the krell_meter list head.
        CHECK(!std::filesystem::exists(themesDir() / "cpu-krell" / "krell_panel.png"));
        const auto memory = theme.surfaces.meterIndicatorByKind.find("memory");
        CHECK(memory != theme.surfaces.meterIndicatorByKind.end());
        if (memory != theme.surfaces.meterIndicatorByKind.end())
            CHECK_EQ(memory->second.image, std::string("krell_meter.png"));
    }

    {
        // GKrellM's frame border/thickness and krell_depth style keys still
        // apply when the art itself came from the compiled-in base.
        const std::filesystem::path source = gkrellmRoot / "Fallback Overrides";
        std::filesystem::create_directories(source, error);
        {
            std::ofstream out(source / "gkrellmrc", std::ios::trunc);
            out << "frame_left_width = 4\nframe_left_border = 1,2,3,4\n"
                   "StyleMeter *.krell_depth = 2\n";
        }
        const ThemeImportResult imported = importGkrellmTheme(source.string());
        CHECK(imported.ok);
        const Theme theme = resolveTheme("fallback-overrides");
        CHECK(theme.surfaces.frameLeft.has_value());
        if (theme.surfaces.frameLeft) {
            CHECK_EQ(theme.surfaces.frameLeft->image, std::string("frame_left.png"));
            CHECK_EQ(theme.surfaces.frameLeft->thickness, 4);
            CHECK_EQ(theme.surfaces.frameLeft->sliceLeft, 1);
            CHECK_EQ(theme.surfaces.frameLeft->sliceRight, 2);
            CHECK_EQ(theme.surfaces.frameLeft->sliceTop, 3);
            CHECK_EQ(theme.surfaces.frameLeft->sliceBottom, 4);
        }
        const auto memory = theme.surfaces.meterIndicatorByKind.find("memory");
        CHECK(memory != theme.surfaces.meterIndicatorByKind.end());
        if (memory != theme.surfaces.meterIndicatorByKind.end()) {
            CHECK_EQ(memory->second.image, std::string("krell_meter.png"));
            CHECK_EQ(memory->second.frames, 2);
        }
    }

    {
        // Alternative variants prefer *_N art and use the same base fallback
        // for images with no variant.
        const std::filesystem::path source = gkrellmRoot / "Alt Panel";
        std::filesystem::create_directories(source, error);
        {
            std::ofstream out(source / "gkrellmrc", std::ios::trunc);
            out << "theme_alternatives = 1\n";
        }
        writeArt(source / "bg_panel.png", 8, 8, qRgb(0x12, 0x34, 0x56));
        writeArt(source / "bg_panel_1.png", 8, 8, qRgb(0x65, 0x43, 0x21));
        const ThemeImportResult imported = importGkrellmTheme(source.string());
        CHECK(imported.ok);
        CHECK_EQ(imported.names.size(), static_cast<std::size_t>(2));
        const Theme base = resolveTheme("alt-panel");
        const Theme alternative = resolveTheme("alt-panel-1");
        CHECK(base.surfaces.panel.has_value());
        CHECK(alternative.surfaces.panel.has_value());
        if (base.surfaces.panel && alternative.surfaces.panel) {
            CHECK_EQ(base.surfaces.panel->image, std::string("bg_panel.png"));
            CHECK_EQ(alternative.surfaces.panel->image, std::string("bg_panel_1.png"));
            CHECK_EQ(base.background, std::string("#123456"));
            CHECK_EQ(alternative.background, std::string("#654321"));
        }
        CHECK(alternative.surfaces.chart.has_value());
        if (alternative.surfaces.chart)
            CHECK_EQ(alternative.surfaces.chart->image, std::string("bg_chart.png"));
        // Phase 7: variants carry metadata and the base stays plain.
        CHECK(base.variantOf.empty());
        CHECK(base.variantLabel.empty());
        CHECK_EQ(alternative.variantOf, std::string("alt-panel"));
        CHECK_EQ(alternative.variantLabel, std::string("Alternative 1"));
    }

    // ---- opt-in GKrellM corpus import/render smoke -----------------------
    // Point XEROTOP_GKRELLM_CORPUS at a directory of GKrellM theme
    // directories (or the GKrellM-Skins.tar.gz contents extracted) to import
    // every theme, resolve it, render it in a vertical and horizontal bar,
    // and assert that applying it in turn never rebuilds the panels or drops
    // graph history. Skipped silently when unset so `make test` stays fast.
    // XEROTOP_GKRELLM_RENDER_DIR optionally saves both offscreen renders; the
    // dev-only tools/gkrellm-compare.sh harness uses it for side-by-side shots.
    if (const char *corpusEnv = std::getenv("XEROTOP_GKRELLM_CORPUS"); corpusEnv && *corpusEnv) {
        const std::filesystem::path corpus(corpusEnv);
        std::filesystem::path renderDir;
        if (const char *renderEnv = std::getenv("XEROTOP_GKRELLM_RENDER_DIR");
            renderEnv && *renderEnv)
            renderDir = renderEnv;
        std::error_code corpusEc;
        if (!renderDir.empty())
            std::filesystem::create_directories(renderDir, corpusEc);

        Config verticalConfig = defaultConfig();
        verticalConfig.panel.clear();
        for (const char *kind : {"cpu", "memory", "net"}) {
            PanelConfig panel = defaultPanelConfig();
            panel.kind = kind;
            panel.graph = true;
            panel.showLabel = true;
            verticalConfig.panel.push_back(panel);
        }
        verticalConfig.bar.edge = Edge::Left;
        verticalConfig.bar.thickness = 100;
        verticalConfig.bar.length = BarLength::pixels(600);
        Config horizontalConfig = verticalConfig;
        horizontalConfig.bar.edge = Edge::Top;

        BarController verticalController(verticalConfig, defaultTheme());
        BarWindow verticalBar(&verticalController);
        BarController horizontalController(horizontalConfig, defaultTheme());
        BarWindow horizontalBar(&horizontalController);
        verticalBar.show();
        horizontalBar.show();
        QApplication::processEvents();

        auto verticalGraphs = verticalBar.findChildren<Graph *>();
        auto horizontalGraphs = horizontalBar.findChildren<Graph *>();
        CHECK(!verticalGraphs.empty() && !horizontalGraphs.empty());
        std::size_t imported = 0;
        for (const auto &entry : std::filesystem::directory_iterator(corpus, corpusEc)) {
            if (!entry.is_directory())
                continue;
            const std::string base = importedGkrellmThemeName(entry.path().string());
            if (base.empty() || base == "default")
                continue;
            const std::string name = std::string("corpus-") + base;
            // Name collision only when a corpus subdir maps to the same name.
            std::filesystem::remove_all(themesDir() / name, corpusEc);
            const ThemeImportResult ir = importGkrellmTheme(entry.path().string(), name);
            CHECK(ir.ok);
            CHECK(ir.notes.find("author dropped") == std::string::npos);
            if (!ir.ok)
                continue;
            const Theme t = resolveTheme(name);

            // Prime both bars, then apply the imported theme in turn. A theme
            // edit must be a restyle: the graph widgets (and their samples)
            // are the same objects after the apply.
            std::vector<std::size_t> verticalCounts;
            for (Graph *graph : verticalGraphs) {
                graph->push({40.0});
                verticalCounts.push_back(graph->sampleCount());
            }
            std::vector<std::size_t> horizontalCounts;
            for (Graph *graph : horizontalGraphs) {
                graph->push({60.0});
                horizontalCounts.push_back(graph->sampleCount());
            }

            Config vApply = verticalConfig;
            vApply.theme = name;
            const ApplyResult vResult = verticalController.apply(vApply, t);
            CHECK(vResult.ok && !vResult.needs.full);
            Config hApply = horizontalConfig;
            hApply.theme = name;
            const ApplyResult hResult = horizontalController.apply(hApply, t);
            CHECK(hResult.ok && !hResult.needs.full);
            if (!vResult.ok || vResult.needs.full || !hResult.ok || hResult.needs.full)
                continue;

            bool historyKept = true;
            for (qsizetype i = 0; i < verticalGraphs.size(); ++i)
                historyKept = historyKept && verticalGraphs[i]->sampleCount() == verticalCounts[i];
            for (qsizetype i = 0; i < horizontalGraphs.size(); ++i)
                historyKept =
                    historyKept && horizontalGraphs[i]->sampleCount() == horizontalCounts[i];
            CHECK(historyKept);

            const QImage verticalImage = renderBar(verticalBar);
            const QImage horizontalImage = renderBar(horizontalBar);
            CHECK(verticalImage.width() > 1 && verticalImage.height() > 1);
            CHECK(horizontalImage.width() > 1 && horizontalImage.height() > 1);
            if (!renderDir.empty()) {
                const auto save = [&renderDir, &name](const QImage &image, const char *suffix) {
                    const std::filesystem::path path = renderDir / (name + suffix);
                    CHECK(image.save(QString::fromStdString(path.string()), "PNG"));
                };
                save(verticalImage, "-vertical.png");
                save(horizontalImage, "-horizontal.png");
            }
            ++imported;
        }
        std::cerr << "gkrellm corpus imported, rendered and restyled: " << imported
                  << " themes\n";
        CHECK(imported > 0);
    }

    std::filesystem::remove_all(root, error);

    // Phase 4: settings import (opt-in / no side effects; pure parser+apply).
    {
        const std::filesystem::path kdir = root / "krellix";
        std::filesystem::create_directories(kdir);
        const std::filesystem::path kcfg = kdir / "settings.conf";
        {
            std::ofstream out(kcfg);
            out << "[window]\n";
            out << "pos_x=120\n";
            out << "pos_y=340\n";
            out << "[appearance]\n";
            out << "panel_width=180\n";
            out << "[update]\n";
            out << "interval_ms=2000\n";
            out << "[monitors]\n";
            out << "order=cpu mem net bogus\n";
            out << "[monitor.mem]\n";
            out << "enabled=true\n";
            out << "[monitor.net]\n";
            out << "enabled=true\n";
            out << "[monitor.cpu]\n";
            out << "enabled=true\n";
            out << "[monitors/cpu]\n";
            out << "warn_percent=80\n";
            out << "critical_percent=95\n";
            out << "[monitors/sensors]\n";
            out << "warn_celsius=70\n";
            out << "crit_celsius=85\n";
        }
        const auto preview = parseKrellixSettings(kcfg.string());
        CHECK(preview.ok);
        CHECK_EQ(preview.backend, std::string("krellix"));
        CHECK(preview.floating.has_value() && *preview.floating);
        CHECK(preview.x.has_value() && *preview.x == 120);
        CHECK(preview.y.has_value() && *preview.y == 340);
        CHECK(preview.thickness.has_value() && *preview.thickness == 180);
        CHECK(preview.panelIntervalSeconds.has_value());
        CHECK(!preview.panelKinds.empty());
        // panel order mapped
        bool sawCpu = false, sawMem = false, sawNet = false;
        for (const auto &k : preview.panelKinds) { sawCpu = sawCpu || k == "cpu"; sawMem = sawMem || k == "memory"; sawNet = sawNet || k == "net"; }
        CHECK(sawCpu && sawMem && sawNet);
        // skipped reports unknown
        bool sawBogus = false;
        for (const auto &sk : preview.skipped) sawBogus = sawBogus || sk.find("bogus") != std::string::npos;
        CHECK(sawBogus);

        // Thresholds are parsed but stay opt-in/unchecked by default.
        CHECK(preview.hasThresholds);
        CHECK_EQ(preview.thresholds.size(), std::size_t(2));
        bool thresholdGroupChecked = false;
        for (const auto &g : preview.groups) {
            if (g.kind == SettingsImportGroupKind::Thresholds) {
                CHECK(g.available);
                thresholdGroupChecked = g.defaultChecked;
            }
        }
        CHECK(!thresholdGroupChecked);
        bool krellCpuLimits = false, krellSensorLimits = false;
        for (const auto &t : preview.thresholds) {
            if (t.kind == "cpu" && t.warnAbove == 80.0 && t.alarmAbove == 95.0)
                krellCpuLimits = true;
            if (t.kind == "sensors" && t.warnAbove == 70.0 && t.alarmAbove == 85.0)
                krellSensorLimits = true;
        }
        CHECK(krellCpuLimits && krellSensorLimits);

        // Apply into a document (no write to disk)
        Document doc;
        QString perr;
                CHECK(doc.parse(QString::fromStdString(std::string(defaultConfigToml())), &perr));
        const auto r = applySettingsImport(doc, preview, false, true, true, false);
        CHECK(r.ok);
        CHECK(doc.getInt("bar.thickness", 0) == 180);
        CHECK(doc.getBool("bar.floating", false) == true);
        CHECK(doc.getInt("bar.x", 0) == 120);
        CHECK(doc.getInt("bar.y", 0) == 340);
        // intervals applied to existing panels
        const toml::array *panels = doc.panelArray();
        CHECK(panels != nullptr);
        bool anyInterval = false;
        if (panels) {
            for (const auto &n : *panels) {
                if (const auto *t = n.as_table()) {
                    if (t->get("interval")) { anyInterval = true; break; }
                }
            }
        }
        CHECK(anyInterval);

        // An existing limit not present in the source is cleared, not left stale.
        doc.setDouble("panel.1.warn_below", 10.0);
        const auto tr = applySettingsImport(doc, preview, false, false, false, true);
        CHECK(tr.ok);
        CHECK(doc.getDouble("panel.1.warn_above", 0.0) == 80.0);
        CHECK(doc.getDouble("panel.1.alarm_above", 0.0) == 95.0);
        CHECK(doc.getDouble("panel.6.warn_above", 0.0) == 70.0);
        CHECK(doc.getDouble("panel.6.alarm_above", 0.0) == 85.0);
        CHECK(doc.getDouble("panel.1.warn_below", 0.0) == 0.0);
    }

    {
        const std::filesystem::path gdir = root / "gkrellm";
        std::filesystem::create_directories(gdir);
        const std::filesystem::path gcfg = gdir / "user-config";
        {
            std::ofstream out(gcfg);
            out << "cpu enable 1\n";
            out << "mem enable 1\n";
            out << "net enable 0\n";
            out << "gkrellm_update_HZ 5\n";
            out << "chart_width 120\n";
            out << "gkrellm_x_position 55\n";
            out << "gkrellm_y_position 66\n";
            out << "float_factor 1000\n";
            out << "cpu chart_config 40 20 3 0 0 0\n";
            out << "mem chart_config Mem 40 100 2 1 0 0\n";
            out << "cpu alert_config values 1 1 1 0\n";
            out << "cpu alert_config limits 95000 80000 0 0\n";
            out << "meminfo mem alert_config values 1 1 0 0\n";
            out << "meminfo mem alert_config limits 90000 75000 0 0\n";
            out << "meminfo swap alert_config limits 100 50 0 0\n";
            out << "sensor \"CPU\" alert_config values 1 1 0 0\n";
            out << "sensor \"CPU\" alert_config limits 85000 70000 0 0\n";
            out << "net eth0 alert_config values 1 1 1 1\n";
            out << "net eth0 alert_config limits 2000000 1000000 5000 1000\n";
        }
        const auto preview = parseGkrellmUserConfig(gcfg.string());
        CHECK(preview.ok);
        CHECK_EQ(preview.backend, std::string("gkrellm"));
        CHECK(preview.thickness.has_value() && *preview.thickness == 120);
        CHECK(preview.x.has_value() && *preview.x == 55);
        CHECK(preview.y.has_value() && *preview.y == 66);
        CHECK(preview.panelIntervalSeconds.has_value());
        bool sawCpu=false, sawMem=false;
        for (const auto &k: preview.panelKinds) { sawCpu = sawCpu || k=="cpu"; sawMem = sawMem || k=="memory"; }
        CHECK(sawCpu && sawMem);

        CHECK(preview.hasThresholds);
        CHECK_EQ(preview.thresholds.size(), std::size_t(4));
        bool gkCpu = false, gkMem = false, gkSensor = false, gkNet = false;
        for (const auto &t : preview.thresholds) {
            if (t.kind == "cpu" && t.alarmAbove == 95.0 && t.warnAbove == 80.0)
                gkCpu = true;
            if (t.kind == "memory" && t.alarmAbove == 90.0 && t.warnAbove == 75.0)
                gkMem = true;
            if (t.kind == "sensors" && t.alarmAbove == 85.0 && t.warnAbove == 70.0)
                gkSensor = true;
            if (t.kind == "net" && t.alarmAbove == 2000.0 && t.warnAbove == 1000.0 &&
                t.warnBelow == 5.0 && t.alarmBelow == 1.0)
                gkNet = true;
        }
        CHECK(gkCpu && gkMem && gkSensor && gkNet);

        CHECK_EQ(preview.chartGrids.size(), std::size_t(2));
        bool chartGroupOff = false;
        for (const auto &g : preview.groups) {
            if (g.kind == SettingsImportGroupKind::ChartScaling) {
                CHECK(g.available);
                chartGroupOff = !g.defaultChecked;
            }
        }
        CHECK(chartGroupOff);
        bool gkCpuGrids = false, gkMemGrids = false;
        for (const auto &grid : preview.chartGrids) {
            if (grid.kind == "cpu" && grid.fixedGrids == 3) gkCpuGrids = true;
            if (grid.kind == "memory" && grid.fixedGrids == 2) gkMemGrids = true;
        }
        CHECK(gkCpuGrids && gkMemGrids);
        bool sawSwapNote = false;
        for (const auto &n : preview.groups) {
            if (n.kind != SettingsImportGroupKind::Thresholds) continue;
            CHECK(!n.defaultChecked);
            for (const auto &note : n.notes)
                sawSwapNote = sawSwapNote || note.find("swap") != std::string::npos;
        }
        CHECK(sawSwapNote);

        Document doc;
        QString perr;
        CHECK(doc.parse(QString::fromStdString(std::string(defaultConfigToml())), &perr));
        const auto r = applySettingsImport(doc, preview, false, false, false, true);
        CHECK(r.ok);
        CHECK(doc.getDouble("panel.1.alarm_above", 0.0) == 95.0);
        CHECK(doc.getDouble("panel.5.warn_below", 0.0) == 5.0);
        CHECK(doc.getDouble("panel.6.alarm_above", 0.0) == 85.0);

        const auto gr = applySettingsImport(doc, preview, false, false, false, false, true);
        CHECK(gr.ok);
        CHECK(doc.getInt("panel.1.graph_fixed_grids", 0) == 3);
        CHECK(doc.getString("panel.1.graph_scale", "") == "gkrellm");
        CHECK(doc.getInt("panel.2.graph_fixed_grids", 0) == 2);
        doc.setString("panel.2.graph_scale", "current");
        const auto gr2 = applySettingsImport(doc, preview, false, false, false, false, true);
        CHECK(gr2.ok);
        CHECK(doc.getString("panel.2.graph_scale", "") == "current");
    }

    if (g_failures != 0) {
        std::cerr << g_failures << " check(s) failed\n";
        return 1;
    }
    std::cout << "all prefs checks passed\n";
    return 0;
}
