// Theme painting tests: the [graph], [meter] and [metrics] theme sections must
// reach the existing widgets without a rebuild. Glossy and flat meters really
// paint differently, grid lines show up, and re-styling a chart never drops its
// history. Everything is rendered offscreen.

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include <QApplication>
#include <QColor>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QRectF>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWidget>

#include "bar_controller.h"
#include "bar_window.h"
#include "panels/panel_util.h"
#include "style.h"
#include "theme.h"
#include "theme_assets.h"
#include "widgets/meter_widgets.h"

namespace {

int failures = 0;

void check(bool condition, const std::string &what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

QImage render(QWidget &widget) {
    QImage image(std::max(1, widget.width()), std::max(1, widget.height()),
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    widget.render(&painter);
    return image;
}

QColor pixel(const QImage &image, int x, int y) {
    return image.pixelColor(std::clamp(x, 0, image.width() - 1),
                            std::clamp(y, 0, image.height() - 1));
}

QImage renderSurface(const xerotop::ThemeAssets &assets, const xerotop::ThemeSurface &surface,
                     const QSize &size) {
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    const bool painted =
        assets.paint(painter, QRectF(QPointF(0.0, 0.0), QSizeF(size)), surface);
    painter.end();
    check(painted, "surface painted");
    return image;
}

QImage renderFrame(const xerotop::ThemeAssets &assets, const xerotop::ThemeSurface &surface,
                   const QSize &size, int frame) {
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    const bool painted =
        assets.paintFrame(painter, QRectF(QPointF(0.0, 0.0), QSizeF(size)), surface, frame);
    painter.end();
    check(painted, "sprite frame painted");
    return image;
}

void testThemeAssets() {
    QTemporaryDir dir;
    check(dir.isValid(), "temporary theme pack directory");
    if (!dir.isValid())
        return;
    QDir root(dir.path());
    check(root.mkpath(QStringLiteral("pack/assets")), "theme pack asset directory");
    const QString packPath = root.filePath(QStringLiteral("pack"));
    const QString assetsPath = packPath + QStringLiteral("/assets");

    // 9-slice: fixed, distinct corners and a stretched, distinct centre.
    QImage sliced(12, 12, QImage::Format_ARGB32_Premultiplied);
    sliced.fill(Qt::transparent);
    {
        QPainter painter(&sliced);
        painter.fillRect(QRect(0, 0, 4, 4), QColor(0, 0, 255));
        painter.fillRect(QRect(8, 0, 4, 4), QColor(0, 255, 0));
        painter.fillRect(QRect(4, 4, 4, 4), QColor(255, 0, 0));
    }
    check(sliced.save(assetsPath + QStringLiteral("/panel.png"), "PNG"), "save 9-slice image");

    // Tile: 4 px red/blue stripes.
    QImage tiled(4, 4, QImage::Format_ARGB32_Premultiplied);
    tiled.fill(QColor(0, 0, 255));
    {
        QPainter painter(&tiled);
        painter.fillRect(QRect(0, 0, 2, 4), QColor(255, 0, 0));
    }
    check(tiled.save(assetsPath + QStringLiteral("/tile.png"), "PNG"), "save tile image");

    // A single white pixel-ish image for tint/opacity.
    QImage white(4, 4, QImage::Format_ARGB32_Premultiplied);
    white.fill(Qt::white);
    check(white.save(assetsPath + QStringLiteral("/white.png"), "PNG"), "save tint image");

    // Four sprite frames: green, blue, red, yellow.
    QImage sprites(32, 4, QImage::Format_ARGB32_Premultiplied);
    sprites.fill(Qt::transparent);
    {
        QPainter painter(&sprites);
        painter.fillRect(QRect(0, 0, 8, 4), QColor(0, 255, 0));
        painter.fillRect(QRect(8, 0, 8, 4), QColor(0, 0, 255));
        painter.fillRect(QRect(16, 0, 8, 4), QColor(255, 0, 0));
        painter.fillRect(QRect(24, 0, 8, 4), QColor(255, 255, 0));
    }
    check(sprites.save(assetsPath + QStringLiteral("/krell.png"), "PNG"), "save sprite sheet");

    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = packPath.toStdString();
    xerotop::ThemeAssets assets;
    assets.setTheme(theme);

    const xerotop::ThemeSurface panel{
        .image = "assets/panel.png",
        .mode = xerotop::SurfaceMode::NineSlice,
        .slice = 4,
    };
    check(assets.has(panel), "nine-slice surface loads");
    const QImage nine = renderSurface(assets, panel, QSize(40, 40));
    const QColor topLeft = pixel(nine, 0, 0);
    const QColor topRight = pixel(nine, 39, 0);
    const QColor centre = pixel(nine, 20, 20);
    check(topLeft.blue() > 200 && topLeft.red() < 30, "9-slice top-left corner is fixed");
    check(topRight.green() > 200 && topRight.red() < 30, "9-slice top-right corner is fixed");
    check(centre.red() > 200 && centre.blue() < 30, "9-slice centre stretches");

    const xerotop::ThemeSurface tile{
        .image = "assets/tile.png",
        .mode = xerotop::SurfaceMode::Tile,
    };
    const QImage tiledImage = renderSurface(assets, tile, QSize(16, 16));
    check(pixel(tiledImage, 0, 0).red() > 200, "tile repeats from the target origin");
    check(pixel(tiledImage, 4, 0).red() > 200, "tile period matches the image width");
    check(pixel(tiledImage, 3, 0).blue() > 200, "tile preserves the source pixels");

    const xerotop::ThemeSurface stretch{
        .image = "assets/tile.png",
        .mode = xerotop::SurfaceMode::Stretch,
    };
    const QImage stretched = renderSurface(assets, stretch, QSize(16, 16));
    check(pixel(stretched, 1, 0).red() > 200, "stretch fills the left side");
    check(pixel(stretched, 14, 0).blue() > 200, "stretch fills the right side");

    const xerotop::ThemeSurface tinted{
        .image = "assets/white.png",
        .mode = xerotop::SurfaceMode::Stretch,
        .tint = "#ff0000",
        .tintOpacity = 1.0,
    };
    const QImage tint = renderSurface(assets, tinted, QSize(8, 8));
    check(pixel(tint, 4, 4).red() > 200 && pixel(tint, 4, 4).green() < 30,
          "surface tint recolours the image");

    const xerotop::ThemeSurface faded{
        .image = "assets/white.png",
        .mode = xerotop::SurfaceMode::Stretch,
        .opacity = 0.5,
    };
    const QImage fade = renderSurface(assets, faded, QSize(8, 8));
    const int alpha = pixel(fade, 4, 4).alpha();
    check(alpha > 100 && alpha < 155, "surface opacity is applied");

    const xerotop::ThemeSurface spritesSurface{
        .image = "assets/krell.png",
        .mode = xerotop::SurfaceMode::Stretch,
        .frames = 4,
    };
    const QImage frame = renderFrame(assets, spritesSurface, QSize(20, 8), 2);
    check(pixel(frame, 10, 4).red() > 200 && pixel(frame, 10, 4).green() < 30,
          "sprite frame follows the value");

    const xerotop::ThemeSurface missing{.image = "assets/nope.png"};
    check(!assets.has(missing), "missing asset fails closed");
    QImage none(8, 8, QImage::Format_ARGB32_Premultiplied);
    none.fill(Qt::transparent);
    QPainter nonePainter(&none);
    check(!assets.paint(nonePainter, QRectF(0, 0, 8, 8), missing),
          "missing asset reports no paint");
    nonePainter.end();

    // A file outside the pack is not reachable with `..`.
    check(white.save(root.filePath(QStringLiteral("outside.png")), "PNG"), "save outside image");
    const xerotop::ThemeSurface outside{.image = "../outside.png"};
    check(!assets.has(outside), "parent traversal is rejected");

    // A symlink inside the pack that points outside is also rejected.
    std::error_code error;
    std::filesystem::create_symlink(root.filePath(QStringLiteral("outside.png")).toStdString(),
                                    root.filePath(QStringLiteral("assets/link.png")).toStdString(),
                                    error);
    if (!error) {
        const xerotop::ThemeSurface link{.image = "assets/link.png"};
        check(!assets.has(link), "symlink escaping the pack is rejected");
    }
}

xerotop::Theme themedTheme() {
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.graphBackground = "#000000";
    theme.graphBackgroundOpacity = 1.0;
    theme.graph.gridColor = "#ff0000";
    theme.graph.gridOpacity = 1.0;
    theme.graph.lineWidth = 1;
    theme.graph.fillOpacity = 0.0;
    theme.metrics.chartGridLines = 2;
    theme.metrics.chartGridWidth = 2;
    theme.meter.track = "#0000ff";
    theme.meter.trackOpacity = 1.0;
    theme.meter.indicator = "#00ff00";
    return theme;
}

void testGraphGrid() {
    const xerotop::Theme theme = themedTheme();
    xerotop::Graph graph(24, xerotop::GraphScale::Fixed, 1.0,
                         {{xerotop::rgbaFromHex("#ffffff", 1.0), false}}, 1.0, false, 0.0, 0.0,
                         Qt::black);
    graph.resize(120, 24);
    graph.setThemeStyle(theme);

    // No samples: only the background and the two grid lines are painted.
    const QImage plain = render(graph);
    const QColor gridPixel = pixel(plain, 60, 8);
    check(gridPixel.red() > 200 && gridPixel.green() < 40 && gridPixel.blue() < 40,
          "chart grid line uses the theme grid colour");
    const QColor gapPixel = pixel(plain, 60, 4);
    check(gapPixel.red() < 40 && gapPixel.green() < 40 && gapPixel.blue() < 40,
          "chart background stays black between grid lines");

    // A theme without grid lines paints a plain background.
    xerotop::Theme noGrid = theme;
    noGrid.metrics.chartGridLines = 0;
    graph.setThemeStyle(noGrid);
    const QImage bare = render(graph);
    const QColor noGridPixel = pixel(bare, 60, 8);
    check(noGridPixel.red() < 40, "disabling grid lines removes them");

    graph.setThemeStyle(theme);
    graph.push({50.0});
    graph.push({60.0});
    const std::size_t samples = graph.sampleCount();
    check(samples == 2, "graph recorded samples");
    graph.setThemeStyle(noGrid);
    check(graph.sampleCount() == samples, "re-styling the chart keeps its history");

    // Standard charts follow the theme height once the widget is flagged.
    xerotop::Graph following(24, xerotop::GraphScale::Fixed, 1.0,
                             {{xerotop::rgbaFromHex("#ffffff", 1.0), false}}, 1.0, false, 0.0,
                             0.0, Qt::black, true);
    xerotop::Theme taller = theme;
    taller.metrics.chartHeight = 30;
    following.setThemeStyle(taller);
    check(following.minimumHeight() == 30, "graph takes the theme chart height");
}

void testMeterStyles() {
    const xerotop::Theme glossy = themedTheme();
    xerotop::Theme flat = glossy;
    flat.meter.style = xerotop::MeterStyle::Flat;

    xerotop::BarMeter meter(8, 100.0, xerotop::rgbaFromHex("#00ff00", 1.0));
    meter.resize(80, 8);
    meter.setValue(100.0);

    meter.setThemeStyle(glossy);
    const QImage glossyImage = render(meter);
    const QColor glossyPixel = pixel(glossyImage, 40, 2);

    meter.setThemeStyle(flat);
    const QImage flatImage = render(meter);
    const QColor flatPixel = pixel(flatImage, 40, 2);

    check(flatPixel.green() > 200 && flatPixel.red() < 20,
          "flat meter is a solid indicator colour");
    check(glossyPixel.red() > flatPixel.red() + 20,
          "glossy meter paints a lighter highlight than flat");
    check(glossyImage != flatImage, "glossy and flat meters render differently");

    // The track colour is theme-owned too (empty meter shows only the track).
    meter.setValue(0.0);
    meter.setThemeStyle(flat);
    const QImage trackImage = render(meter);
    const QColor trackPixel = pixel(trackImage, 40, 4);
    check(trackPixel.blue() > 200 && trackPixel.red() < 20,
          "meter track uses the theme track colour");

    xerotop::CoresMeter cores(24, xerotop::rgbaFromHex("#00ff00", 1.0));
    cores.resize(40, 24);
    cores.setValues({100.0});
    cores.setThemeStyle(glossy);
    const QImage coresGlossy = render(cores);
    cores.setThemeStyle(flat);
    const QImage coresFlat = render(cores);
    check(coresGlossy != coresFlat, "cores meter honours the meter style");
}

void testSurfaceWiring() {
    QTemporaryDir dir;
    check(dir.isValid(), "surface wiring directory");
    if (!dir.isValid())
        return;
    QDir root(dir.path());
    check(root.mkpath(QStringLiteral("pack/assets")), "surface wiring asset directory");
    const QString packPath = root.filePath(QStringLiteral("pack"));

    QImage solid(8, 8, QImage::Format_ARGB32_Premultiplied);
    solid.fill(QColor(0, 128, 128));
    check(solid.save(packPath + QStringLiteral("/assets/solid.png"), "PNG"),
          "save surface wiring image");

    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = packPath.toStdString();
    theme.graphBackground = "#ff0000";
    theme.graphBackgroundOpacity = 1.0;
    theme.meter.track = "#ff0000";
    theme.meter.trackOpacity = 1.0;
    const xerotop::ThemeSurface stretch{
        .image = "assets/solid.png",
        .mode = xerotop::SurfaceMode::Stretch,
    };
    theme.surfaces.chart = stretch;
    theme.surfaces.panel = stretch;
    theme.surfaces.meterTrack = stretch;
    xerotop::ThemeAssets assets;
    assets.setTheme(theme);

    // Chart background prefers the pack image over the palette background.
    xerotop::Graph graph(40, xerotop::GraphScale::Fixed, 1.0,
                         {{xerotop::rgbaFromHex("#ffffff", 1.0), false}}, 1.0, false, 0.0,
                         0.0, Qt::black);
    graph.resize(60, 40);
    graph.setThemeAssets(&assets);
    graph.setThemeStyle(theme);
    const QColor chart = pixel(render(graph), 30, 20);
    check(chart.green() > 80 && chart.blue() > 80 && chart.red() < 40,
          "graph paints the theme chart surface");

    // Without assets the chart falls back to the palette background.
    xerotop::ThemeAssets none;
    graph.setThemeAssets(&none);
    const QColor fallback = pixel(render(graph), 30, 20);
    check(fallback.red() > 200, "graph falls back without a pack");

    // Meter track: the image wins over the theme track colour.
    xerotop::BarMeter meter(8, 100.0, xerotop::rgbaFromHex("#00ff00", 1.0));
    meter.resize(80, 8);
    meter.setValue(0.0);
    meter.setThemeAssets(&assets);
    meter.setThemeStyle(theme);
    const QColor track = pixel(render(meter), 40, 4);
    check(track.green() > 80 && track.blue() > 80 && track.red() < 40,
          "meter paints the theme track surface");
    meter.setThemeAssets(&none);
    const QColor trackFallback = pixel(render(meter), 40, 4);
    check(trackFallback.red() > 200 && trackFallback.green() < 40,
          "meter track falls back to the theme colour");

    // Panel surface sits behind the panel contents.
    auto *panel = xerotop::panelBox();
    panel->resize(40, 40);
    panel->setTheme(theme, &assets);
    const QColor panelPixel = pixel(render(*panel), 20, 20);
    check(panelPixel.green() > 80 && panelPixel.blue() > 80 && panelPixel.red() < 40,
          "panel paints the theme panel surface");
    panel->setTheme(theme, &none);
    const QColor barePanel = pixel(render(*panel), 20, 20);
    check(barePanel != panelPixel, "panel falls back to no surface");
    delete panel;
}

void testPanelMetrics() {
    const xerotop::Theme defaults = xerotop::defaultTheme();
    QWidget *box = xerotop::panelBox();
    auto *layout = qobject_cast<QVBoxLayout *>(box->layout());
    check(layout != nullptr, "panel box has a vertical layout");
    if (layout) {
        check(layout->contentsMargins().left() == defaults.metrics.panelPadding,
              "default panel padding");
        check(layout->spacing() == defaults.metrics.panelSpacing, "default panel spacing");
    }
    delete box;

    xerotop::ThemeMetrics metrics;
    metrics.panelPadding = 9;
    metrics.panelSpacing = 5;
    box = xerotop::panelBox(metrics);
    layout = qobject_cast<QVBoxLayout *>(box->layout());
    check(layout != nullptr, "themed panel box has a vertical layout");
    if (layout) {
        check(layout->contentsMargins().left() == 9, "theme panel padding applies");
        check(layout->contentsMargins().right() == 9, "theme panel padding is symmetric");
        check(layout->spacing() == 5, "theme panel spacing applies");
    }
    delete box;
}

void testLiveRestyle() {
    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    // Keep the bar to meter panels only: no taskbar/tray hosts are created.
    for (const char *kind : {"cpu", "memory", "volume", "battery"}) {
        xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
        panel.kind = kind;
        panel.graph = true;
        panel.showLabel = true;
        config.panel.push_back(panel);
    }
    config.bar.meterThickness = 0; // let the theme choose the meter height

    xerotop::Theme theme = xerotop::defaultTheme();
    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);

    const auto graphs = window.findChildren<xerotop::Graph *>();
    check(!graphs.empty(), "bar built meter charts");
    if (graphs.empty())
        return;
    // The bar primes every panel once when it is built, so start from the
    // current sample count and only assert that the new samples are kept.
    std::vector<std::size_t> counts;
    for (xerotop::Graph *graph : graphs) {
        const std::size_t before = graph->sampleCount();
        graph->push({40.0});
        graph->push({55.0});
        graph->push({70.0});
        counts.push_back(graph->sampleCount());
        check(counts.back() == before + 3, "bar chart recorded samples");
    }

    const auto meters = window.findChildren<xerotop::BarMeter *>();
    check(!meters.empty(), "bar built level meters");
    const int beforeHeight = meters.empty() ? 0 : meters.front()->minimumHeight();
    check(beforeHeight == 7, "fallback meter height is 7 px");

    xerotop::Theme styled = theme;
    styled.meter.style = xerotop::MeterStyle::Flat;
    styled.metrics.chartGridLines = 2;
    styled.metrics.chartHeight = 30;
    styled.metrics.meterHeight = 11;
    styled.metrics.panelPadding = 9;
    styled.metrics.panelSpacing = 5;

    const xerotop::ApplyResult result = controller.apply(config, styled);
    check(result.ok, "metrics-only theme edit applies");
    check(result.needs.restyle && !result.needs.full,
          "metrics-only theme edit is a restyle, not a rebuild");

    bool historyKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        historyKept = historyKept && graphs[i]->sampleCount() == counts[i];
    check(historyKept, "theme restyle keeps chart history");
    check(graphs.front()->minimumHeight() == 30, "theme restyle changes chart height");
    check(!meters.empty() && meters.front()->minimumHeight() == 11,
          "theme restyle changes meter height");

    bool paddingApplied = true;
    int panels = 0;
    for (QWidget *widget : window.findChildren<QWidget *>()) {
        if (widget->property("role").toString() != QLatin1String("panel"))
            continue;
        ++panels;
        if (auto *layout = qobject_cast<QVBoxLayout *>(widget->layout()))
            paddingApplied = paddingApplied && layout->contentsMargins().left() == 9 &&
                             layout->spacing() == 5;
    }
    check(panels > 0, "panel boxes exist on the bar");
    check(paddingApplied, "theme restyle changes panel padding/spacing");

    // Adding a pack surface is also a restyle, not a rebuild.
    xerotop::Theme surfaced = styled;
    surfaced.surfaces.chart =
        xerotop::ThemeSurface{.image = "assets/chart.png",
                              .mode = xerotop::SurfaceMode::Tile};
    const xerotop::ApplyResult surfaceResult = controller.apply(config, surfaced);
    check(surfaceResult.ok, "surface-only theme edit applies");
    check(surfaceResult.needs.restyle && !surfaceResult.needs.full,
          "surface-only theme edit is a restyle, not a rebuild");
    bool surfaceHistoryKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        surfaceHistoryKept = surfaceHistoryKept && graphs[i]->sampleCount() == counts[i];
    check(surfaceHistoryKept, "surface restyle keeps chart history");
}

QString roleBlock(const QString &css, const char *role) {
    const QString marker =
        QStringLiteral("QLabel[role=\"") + QLatin1String(role) + QStringLiteral("\"] {");
    const int start = css.indexOf(marker);
    if (start < 0)
        return {};
    const int end = css.indexOf(QLatin1Char('}'), start);
    return end < 0 ? QString() : css.mid(start, end - start);
}

void testFontWeights() {
    const xerotop::Config config;
    xerotop::Theme theme;
    const QString defaults = xerotop::buildStylesheet(theme, config);
    check(roleBlock(defaults, "label").contains(QStringLiteral("font-weight: bold")),
          "labels are bold by default");
    check(!roleBlock(defaults, "value").contains(QStringLiteral("font-weight: bold")),
          "values are normal by default");

    theme.labelBold = false;
    theme.valueBold = true;
    const QString krellix = xerotop::buildStylesheet(theme, config);
    check(!roleBlock(krellix, "label").contains(QStringLiteral("font-weight: bold")),
          "label_bold = false drops the label weight");
    check(roleBlock(krellix, "value").contains(QStringLiteral("font-weight: bold")),
          "value_bold = true bolds values");
}

// True when any pixel is close to the wanted colour (text is antialiased).
bool hasColor(const QImage &image, const QColor &wanted) {
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            const QColor c = image.pixelColor(x, y);
            if (c.alpha() > 200 && std::abs(c.red() - wanted.red()) < 40 &&
                std::abs(c.green() - wanted.green()) < 40 &&
                std::abs(c.blue() - wanted.blue()) < 40)
                return true;
        }
    }
    return false;
}

// Without the window background, so a translucent border keeps its own alpha.
QColor borderPixel(QWidget &widget) {
    QImage image(widget.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    widget.render(&image, QPoint(), QRegion(), QWidget::DrawChildren);
    return pixel(image, 1, widget.height() / 2);
}

void testPanelBorderColor() {
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.metrics.panelBorder = 4;
    theme.muted = "#00ff00";

    auto *panel = xerotop::panelBox();
    panel->resize(40, 40);
    panel->setTheme(theme, nullptr);
    const QColor fallback = borderPixel(*panel);
    check(fallback.green() > 200 && fallback.red() < 40 && std::abs(fallback.alpha() - 128) < 3,
          "an unset border colour keeps muted at half alpha");

    theme.panelBorderColor = "#ff0000";
    panel->setTheme(theme, nullptr);
    const QColor colored = borderPixel(*panel);
    check(colored.red() > 200 && colored.green() < 40 && colored.alpha() == 255,
          "panel_border_color paints the border");

    theme.panelBorderOpacity = 0.25;
    panel->setTheme(theme, nullptr);
    check(std::abs(borderPixel(*panel).alpha() - 64) < 3,
          "panel_border_opacity applies to the border colour");
    delete panel;
}

void testAccentRestyle() {
    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    for (const char *kind : {"header", "uptime", "cpu"}) {
        xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
        panel.kind = kind;
        panel.graph = true;
        panel.showLabel = true;
        config.panel.push_back(panel);
    }

    const xerotop::Theme theme = xerotop::defaultTheme();
    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);

    QLabel *clock = nullptr;
    QLabel *label = nullptr;
    for (QLabel *candidate : window.findChildren<QLabel *>()) {
        const QString role = candidate->property("role").toString();
        if (role == QLatin1String("clock-time"))
            clock = candidate;
        else if (role == QLatin1String("label") && !label)
            label = candidate;
    }
    QWidget *meterRow = nullptr;
    for (QWidget *candidate : window.findChildren<QWidget *>()) {
        if (candidate->property("role").toString() == QLatin1String("text-meter"))
            meterRow = candidate;
    }
    auto *graph = window.findChild<xerotop::Graph *>();
    check(clock && label && meterRow && graph, "bar built clock, label, uptime row and chart");
    if (!clock || !label || !meterRow || !graph)
        return;
    graph->push({40.0});
    const std::size_t samples = graph->sampleCount();

    const QColor magenta(255, 0, 255);
    const QColor blue(0, 0, 255);
    clock->resize(120, 40);
    label->resize(120, 40);
    meterRow->resize(120, 24);
    clock->ensurePolished();
    check(!hasColor(render(*clock), magenta), "the default clock does not use the accent");
    check(!hasColor(render(*meterRow), blue), "the uptime row has no background by default");

    xerotop::Theme accented = theme;
    accented.clock = "#ff00ff";
    accented.textMeterBg = "#0000ff";
    const xerotop::ApplyResult result = controller.apply(config, accented);
    check(result.ok && result.needs.restyle && !result.needs.full,
          "an accent edit is a restyle, not a rebuild");
    check(graph->sampleCount() == samples, "accent restyle keeps chart history");

    clock->ensurePolished();
    label->ensurePolished();
    meterRow->ensurePolished();
    check(hasColor(render(*clock), magenta), "the clock renders the clock colour");
    check(!hasColor(render(*label), magenta), "other labels are not recoloured");
    check(hasColor(render(*meterRow), blue), "the uptime row paints text_meter_bg");
}

void testClockStylesheet() {
    const xerotop::Config config;
    xerotop::Theme theme;
    check(roleBlock(xerotop::buildStylesheet(theme, config), "clock-time")
              .contains(QStringLiteral("font-weight: bold")),
          "the clock is bold by default");
    theme.clockBold = false;
    theme.clock = "#ff00ff";
    const QString css = xerotop::buildStylesheet(theme, config);
    check(!roleBlock(css, "clock-time").contains(QStringLiteral("font-weight: bold")),
          "clock_bold = false drops the clock weight");
    for (const char *role : {"clock-ampm", "clock-date", "clock-daynum", "label"})
        check(!roleBlock(css, role).contains(QStringLiteral("#ff00ff")),
              std::string("clock colour stays off ") + role);
}

void testFloatingDrag() {
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "xerotop-qt-drag-test";
    std::error_code error;
    std::filesystem::remove_all(root, error);
    const std::string oldXdg =
        std::getenv("XDG_CONFIG_HOME") ? std::getenv("XDG_CONFIG_HOME") : "";
    setenv("XDG_CONFIG_HOME", root.c_str(), 1);

    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
    panel.kind = "cpu";
    panel.graph = true;
    config.panel.push_back(panel);
    config.bar.edge = xerotop::Edge::Top;
    config.bar.floating = true;
    config.bar.x = 10;
    config.bar.y = 10;

    xerotop::Theme theme = xerotop::defaultTheme();
    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);

    auto *graph = window.findChild<xerotop::Graph *>();
    check(graph != nullptr, "the floating bar built its graph");

    const QPoint local(5, 5);
    const QPoint global = window.mapToGlobal(local);
    const QPoint delta(40, 25);
    const QPoint moved = global + delta;

    QMouseEvent press(QEvent::MouseButtonPress, QPointF(local), QPointF(global),
                      Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &press);
    // First frame: the surface is still at the press position, so the pointer
    // is reported delta away from the grab point.
    QMouseEvent move(QEvent::MouseMove, QPointF(local + delta), QPointF(moved),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &move);
    // The compositor presented that frame, so the surface now sits delta away
    // from the press position.
    window.dragPositionApplied();
    // Second frame: a pointer that only travelled another (10,10) is reported
    // (10,10) from the grab point again. The bar must add that step instead of
    // jumping back to the press origin.
    const QPoint drift(10, 10);
    QMouseEvent move2(QEvent::MouseMove, QPointF(local + drift),
                      QPointF(global + drift), Qt::NoButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&window, &move2);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(local + drift),
                        QPointF(global + drift), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&window, &release);

    check(controller.config().bar.floating, "drag keeps the bar floating");
    check(controller.config().bar.x == config.bar.x + delta.x() + drift.x(),
          "drag tracks the pointer one-to-one across frames");
    check(controller.config().bar.y == config.bar.y + delta.y() + drift.y(),
          "drag tracks the pointer one-to-one across frames (y)");
    check(controller.pendingNeeds().relayout && !controller.pendingNeeds().full,
          "drag is a relayout, not a panel rebuild");
    check(window.findChild<xerotop::Graph *>() == graph,
          "drag keeps the existing graph widget");
    check(std::filesystem::exists(root / "xerotop-qt" / "config.toml"),
          "drag persists the floating placement");

    // A fast pointer outruns the compositor: several motion events arrive
    // before the frame that applies the first one. Each event reports the
    // pointer relative to the surface that has *not* moved yet, so the bar must
    // not add every step on top of the previous request. Doing so overshoots by
    // the accumulated travel and then clamps/bounces at the screen edge.
    const QPoint fastStart(controller.config().bar.x, controller.config().bar.y);
    auto sendMove = [&window, &local](const QPoint &offset) {
        QMouseEvent move(QEvent::MouseMove, QPointF(local + offset),
                         QPointF(window.mapToGlobal(local + offset)),
                         Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(&window, &move);
    };
    QMouseEvent fastPress(QEvent::MouseButtonPress, QPointF(local),
                          QPointF(window.mapToGlobal(local)), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &fastPress);
    // Two motions before any presented frame: 60/30 of travel, not 30 + 60.
    sendMove(QPoint(30, 0));
    sendMove(QPoint(60, 30));
    // The compositor presents the move to +60/+30, so the surface is there now
    // and a pointer that travelled another 15/15 reports 15/15 from the grab
    // point. A second sample reaches 20/20 before the drop; only the newest one
    // counts, so the bar must not add 15 + 20 of travel.
    window.dragPositionApplied();
    sendMove(QPoint(15, 15));
    sendMove(QPoint(20, 20));
    QMouseEvent fastRelease(QEvent::MouseButtonRelease, QPointF(local + QPoint(20, 20)),
                            QPointF(window.mapToGlobal(local + QPoint(20, 20))),
                            Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &fastRelease);
    check(controller.config().bar.x == fastStart.x() + 80,
          "a drag that outruns the compositor does not overshoot (x)");
    check(controller.config().bar.y == fastStart.y() + 50,
          "a drag that outruns the compositor does not overshoot (y)");

    // Wayland button events carry no coordinates, so Qt repeats the last
    // motion's surface-local position for the release. Once the bar has moved
    // under the cursor that point is stale; the drop must use the last motion
    // target instead of applying the stale offset a second time.
    const QPoint staleStart(controller.config().bar.x, controller.config().bar.y);
    const QPoint staleTravel(20, 0);
    QMouseEvent stalePress(QEvent::MouseButtonPress, QPointF(local),
                           QPointF(window.mapToGlobal(local)), Qt::LeftButton,
                           Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &stalePress);
    sendMove(staleTravel);
    window.dragPositionApplied(); // the surface is at staleTravel now
    QMouseEvent staleRelease(QEvent::MouseButtonRelease,
                             QPointF(local + staleTravel),
                             QPointF(window.mapToGlobal(local + staleTravel)),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &staleRelease);
    check(controller.config().bar.x == staleStart.x() + staleTravel.x(),
          "a stale release coordinate does not shift the dropped bar");

    if (oldXdg.empty())
        unsetenv("XDG_CONFIG_HOME");
    else
        setenv("XDG_CONFIG_HOME", oldXdg.c_str(), 1);
    std::filesystem::remove_all(root, error);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    testGraphGrid();
    testMeterStyles();
    testSurfaceWiring();
    testFontWeights();
    testClockStylesheet();
    testPanelBorderColor();
    testPanelMetrics();
    testThemeAssets();
    testLiveRestyle();
    testAccentRestyle();
    testFloatingDrag();

    if (failures == 0)
        std::cout << "theme style tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
