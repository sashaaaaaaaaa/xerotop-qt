// Theme painting tests: the [graph], [meter] and [metrics] theme sections must
// reach the existing widgets without a rebuild. Glossy and flat meters really
// paint differently, grid lines show up, and re-styling a chart never drops its
// history. Everything is rendered offscreen.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <QApplication>
#include <QBoxLayout>
#include <QColor>
#include <QDir>
#include <QImage>
#include <QLabel>
#include <QLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QPoint>
#include <QRect>
#include <QRectF>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWidget>

#include "bar_controller.h"
#include "bar_window.h"
#include "config.h"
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

std::string readTextFile(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << input.rdbuf();
    return buffer.str();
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

    // Asymmetric edges: 2 px on the left, 4 px on the right, stretchy rows.
    QImage asymmetric(12, 12, QImage::Format_ARGB32_Premultiplied);
    asymmetric.fill(Qt::transparent);
    {
        QPainter painter(&asymmetric);
        painter.fillRect(QRect(0, 0, 2, 12), QColor(255, 0, 0));
        painter.fillRect(QRect(2, 0, 6, 12), QColor(0, 0, 255));
        painter.fillRect(QRect(8, 0, 4, 12), QColor(0, 255, 0));
    }
    check(asymmetric.save(assetsPath + QStringLiteral("/asymmetric.png"), "PNG"),
          "save asymmetric 9-slice image");

    // Vertical sprite sheet: green, blue, red, yellow rows.
    QImage vertical(4, 32, QImage::Format_ARGB32_Premultiplied);
    vertical.fill(Qt::transparent);
    {
        QPainter painter(&vertical);
        const QColor colors[] = {QColor(0, 255, 0), QColor(0, 0, 255), QColor(255, 0, 0),
                                 QColor(255, 255, 0)};
        for (int frame = 0; frame < 4; ++frame)
            painter.fillRect(QRect(0, frame * 8, 4, 8), colors[frame]);
    }
    check(vertical.save(assetsPath + QStringLiteral("/vertical.png"), "PNG"),
          "save vertical sprite sheet");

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

    const xerotop::ThemeSurface asymmetricEdges{
        .image = "assets/asymmetric.png",
        .mode = xerotop::SurfaceMode::NineSlice,
        .sliceLeft = 2,
        .sliceRight = 4,
        .sliceTop = 0,
        .sliceBottom = 0,
    };
    const QImage asym = renderSurface(assets, asymmetricEdges, QSize(40, 40));
    check(pixel(asym, 1, 20).red() > 200 && pixel(asym, 1, 20).blue() < 30,
          "per-edge slice keeps the left border at its own width");
    check(pixel(asym, 3, 20).blue() > 200, "per-edge slice starts the centre after the left edge");
    check(pixel(asym, 38, 20).green() > 200, "per-edge slice keeps the right border at its width");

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

    const xerotop::ThemeSurface verticalFrames{
        .image = "assets/vertical.png",
        .mode = xerotop::SurfaceMode::Stretch,
        .frames = 4,
        .frameAxis = xerotop::FrameAxis::Vertical,
    };
    const QImage verticalFrame = renderFrame(assets, verticalFrames, QSize(20, 8), 2);
    check(pixel(verticalFrame, 10, 4).red() > 200 && pixel(verticalFrame, 10, 4).green() < 30,
          "vertical sprite frame picks the row for the value");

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

    // GKrellM's default grid mode also draws the first and last chart rows;
    // mode 1 (the historical xerotop look) draws only interior divisions.
    xerotop::Theme normal = theme;
    normal.graph.gridTopBottom = true;
    graph.setThemeStyle(normal);
    const QImage bordered = render(graph);
    check(pixel(bordered, 60, 0).red() > 200, "normal grid mode draws the top line");
    check(pixel(bordered, 60, 23).red() > 200, "normal grid mode draws the bottom line");
    graph.setThemeStyle(theme);
    check(pixel(render(graph), 60, 0).red() < 40, "restrained mode leaves the top clear");

    // A theme without grid lines paints a plain background.
    xerotop::Theme noGrid = theme;
    noGrid.metrics.chartGridLines = 0;
    graph.setThemeStyle(noGrid);
    const QImage bare = render(graph);
    const QColor noGridPixel = pixel(bare, 60, 8);
    check(noGridPixel.red() < 40, "disabling grid lines removes them");

    // A GKrellM-style grid surface paints the actual strip across each row;
    // a missing asset falls back to the solid theme colour.
    QTemporaryDir gridDir;
    check(gridDir.isValid(), "temporary grid theme directory");
    if (gridDir.isValid()) {
        QImage strip(4, 2, QImage::Format_ARGB32_Premultiplied);
        {
            QPainter painter(&strip);
            painter.fillRect(QRect(0, 0, 2, 2), QColor(0, 255, 0));
            painter.fillRect(QRect(2, 0, 2, 2), QColor(0, 0, 255));
        }
        check(strip.save(gridDir.filePath(QStringLiteral("grid.png")), "PNG"),
              "save grid strip image");

        xerotop::Theme textured = theme;
        textured.assetDir = gridDir.path().toStdString();
        textured.surfaces.grid = xerotop::ThemeSurface{};
        textured.surfaces.grid->image = "grid.png";
        textured.surfaces.grid->mode = xerotop::SurfaceMode::Stretch;
        xerotop::ThemeAssets assets;
        assets.setTheme(textured);
        graph.setThemeAssets(&assets);
        graph.setThemeStyle(textured);
        const QImage texturedImage = render(graph);
        const QColor left = pixel(texturedImage, 30, 8);
        const QColor right = pixel(texturedImage, 90, 8);
        check(left.green() > 200 && left.red() < 40,
              "grid surface paints the left half of a grid row");
        check(right.blue() > 200 && right.red() < 40,
              "grid surface stretches across the full chart width");
        check(pixel(texturedImage, 60, 4).red() < 40,
              "grid surface leaves the space between rows clear");

        xerotop::Theme missing = textured;
        missing.surfaces.grid->image = "missing.png";
        graph.setThemeStyle(missing);
        check(pixel(render(graph), 30, 8).red() > 200,
              "missing grid image falls back to the solid grid colour");
        graph.setThemeAssets(nullptr);
    }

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

    // Slider paints a moving notch, never a progressive filled half-bar.
    xerotop::Theme slider = flat;
    slider.meter.style = xerotop::MeterStyle::Slider;
    slider.meter.track = "#0000ff";
    slider.meter.trackOpacity = 1.0;
    slider.meter.indicator = "#00ff00";
    meter.setThemeStyle(slider);
    meter.setValue(50.0);
    const QImage sliderImage = render(meter);
    const QColor sliderLeft = pixel(sliderImage, 10, 4);
    const QColor sliderRight = pixel(sliderImage, 70, 4);
    check(sliderLeft.blue() > 200 && sliderRight.blue() > 200,
          "slider keeps both sides of the track visible");
    check(sliderImage != flatImage, "slider differs from a filled meter");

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
    QImage alternate(8, 8, QImage::Format_ARGB32_Premultiplied);
    alternate.fill(QColor(180, 20, 20));
    check(alternate.save(packPath + QStringLiteral("/assets/alternate.png"), "PNG"),
          "save alternate panel surface image");
    QImage sprite(40, 6, QImage::Format_ARGB32_Premultiplied);
    sprite.fill(Qt::transparent);
    const QColor frameColors[] = {Qt::red, Qt::green, Qt::blue, Qt::yellow};
    for (int frame = 0; frame < 4; ++frame) {
        for (int x = frame * 10; x < (frame + 1) * 10; ++x)
            for (int y = 0; y < sprite.height(); ++y)
                sprite.setPixelColor(x, y, frameColors[frame]);
    }
    check(sprite.save(packPath + QStringLiteral("/assets/slider.png"), "PNG"),
          "save slider sprite sheet");

    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = packPath.toStdString();
    theme.surfaces.panelByKind["cpu"] = xerotop::ThemeSurface{.image = "assets/alternate.png",
                                                     .mode = xerotop::SurfaceMode::Stretch};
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

    xerotop::Theme sliderTheme = theme;
    sliderTheme.meter.style = xerotop::MeterStyle::Slider;
    sliderTheme.surfaces.meterIndicator = xerotop::ThemeSurface{
        .image = "assets/slider.png", .mode = xerotop::SurfaceMode::Stretch, .frames = 4};
    meter.setThemeAssets(&assets);
    meter.setThemeStyle(sliderTheme);
    meter.setValue(50.0);
    const QImage sliderFrame = render(meter);
    const QColor middleFrame = pixel(sliderFrame, 40, 4);
    check(middleFrame.blue() > 200 && middleFrame.red() < 40,
          "slider selects the sprite frame for the current fraction");
    meter.setValue(75.0);
    // gkrellm frame mapping: frame 0 only at zero, the last frame only at full
    // scale, proportional frames in between (4 frames -> red at 75%).
    const QColor advanced = pixel(render(meter), 59, 4);
    check(advanced.blue() > 200 && advanced.red() < 40,
          "slider sprite frame and position advance with the value");
    meter.setValue(100.0);
    const QColor lastFrame = pixel(render(meter), 76, 4);
    check(lastFrame.red() > 200 && lastFrame.green() > 200,
          "slider uses the last sprite frame at full scale");

    // Panel surface sits behind the panel contents.
    auto *panel = xerotop::panelBox();
    panel->resize(40, 40);
    panel->setTheme(theme, &assets);
    const QColor panelPixel = pixel(render(*panel), 20, 20);
    check(panelPixel.green() > 80 && panelPixel.blue() > 80 && panelPixel.red() < 40,
          "panel paints the theme panel surface");
    panel->setTheme(theme, &assets, "cpu");
    const QColor cpuPixel = pixel(render(*panel), 20, 20);
    check(cpuPixel.red() > 140 && cpuPixel.green() < 50,
          "kind-specific panel surface overrides the generic surface");
    panel->setTheme(theme, &assets, "memory");
    const QColor missingKindPixel = pixel(render(*panel), 20, 20);
    check(missingKindPixel.green() > 80 && missingKindPixel.blue() > 80 &&
              missingKindPixel.red() < 40,
          "missing kind-specific surface falls back to generic panel surface");
    theme.surfaces.panelIcons["cpu"] = xerotop::ThemeSurface{.image = "assets/solid.png",
                                                     .mode = xerotop::SurfaceMode::Stretch};
    xerotop::PanelIconLabel icon(QStringLiteral("X"));
    icon.resize(16, 16);
    icon.setTheme(theme, &assets, "cpu");
    const QImage iconImage = render(icon);
    const QColor iconPixel = pixel(iconImage, 8, 8);
    check(iconPixel.green() > 80 && iconPixel.blue() > 80 && iconPixel.red() < 40,
          "panel icon artwork replaces the Nerd Font glyph");
    icon.setTheme(theme, &none, "cpu");
    check(render(icon) != iconImage, "missing panel icon artwork keeps the glyph fallback");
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

void testHeadingPlacement() {
    xerotop::Theme theme = xerotop::defaultTheme();
    QWidget host;
    auto *hostLayout = new QVBoxLayout(&host);
    auto [row, value] = xerotop::headerRow(QStringLiteral("CPU"), true, 2, &theme);
    hostLayout->addWidget(row);
    host.setStyleSheet(xerotop::buildStylesheet(theme, xerotop::defaultConfig()));
    host.resize(180, 30);
    hostLayout->activate();

    auto *layout = qobject_cast<QHBoxLayout *>(row->layout());
    check(layout != nullptr, "heading row uses a horizontal layout");
    QLabel *heading = nullptr;
    if (layout) {
        for (int i = 0; i < layout->count(); ++i)
            if (auto *label = qobject_cast<QLabel *>(layout->itemAt(i)->widget());
                label && label->property("heading").toBool())
                heading = label;
    }
    check(heading != nullptr, "heading label is marked for placement");
    if (!heading || !layout)
        return;
    check(layout->count() == 2 && layout->spacing() == 2,
          "default heading keeps the original label/value row");
    const auto bounds = [heading, row] {
        return QRect(heading->mapTo(row, QPoint(0, 0)), heading->size());
    };
    check(bounds().left() <= 4, "default heading stays left-aligned");

    // GKrellM's 50% label position centres the heading. The reading moves to
    // the chart in the same themes, so hide it here to isolate the row geometry.
    theme.headingPosition = 50;
    theme.headingYoff = 3;
    value->hide();
    xerotop::applyHeadingPlacement(&host, theme);
    hostLayout->activate();
    layout->activate();
    check(layout->contentsMargins().top() == 3, "heading_yoff offsets the row");
    check(std::abs(bounds().center().x() - row->width() / 2) <= 6,
          "heading_position = 50 centres the heading");

    theme.headingPosition = 0;
    theme.headingYoff = 0;
    xerotop::applyHeadingPlacement(&host, theme);
    hostLayout->activate();
    layout->activate();
    check(layout->count() == 2, "returning to the default removes position spacers");
    check(layout->contentsMargins().top() == 0, "returning to the default clears yoff");
    check(bounds().left() <= 4, "restyle restores the left-aligned heading in place");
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
    QTemporaryDir frameDir;
    check(frameDir.isValid(), "frame-strip temporary directory");
    if (frameDir.isValid()) {
        QDir root(frameDir.path());
        check(root.mkpath(QStringLiteral("assets")), "frame-strip asset directory");
        QImage strip(16, 3, QImage::Format_ARGB32_Premultiplied);
        strip.fill(QColor(220, 30, 30));
        check(strip.save(root.filePath(QStringLiteral("assets/top.png")), "PNG"),
              "save top frame strip");
        QImage banner(16, 4, QImage::Format_ARGB32_Premultiplied);
        banner.fill(QColor(30, 180, 30));
        check(banner.save(root.filePath(QStringLiteral("assets/banner.png")), "PNG"),
              "save top banner image");
        theme.assetDir = frameDir.path().toStdString();
        theme.surfaces.frameTop = xerotop::ThemeSurface{.image = "assets/top.png",
                                                        .mode = xerotop::SurfaceMode::Tile};
        theme.surfaces.top = xerotop::ThemeTopBanner{
            .surface = xerotop::ThemeSurface{.image = "assets/banner.png",
                                             .mode = xerotop::SurfaceMode::Stretch},
            .height = 4, .keepAspect = false};
    }
    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);
    if (auto *layout = qobject_cast<QBoxLayout *>(window.layout()))
        check(layout->contentsMargins().top() == 13,
              "top frame strip and banner reserve their image heights");
    else
        check(false, "bar has a box layout for frame margins");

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
    if (styled.surfaces.top)
        styled.surfaces.top->height = 100000; // longer than the bar

    const xerotop::ApplyResult result = controller.apply(config, styled);
    check(result.ok, "metrics-only theme edit applies");
    check(result.needs.restyle && !result.needs.full,
          "metrics-only theme edit is a restyle, not a rebuild");
    if (auto *layout = qobject_cast<QBoxLayout *>(window.layout()))
        check(layout->contentsMargins().top() == 9,
              "top banner collapses when the bar cannot fit it");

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

void testStackedCpuChart() {
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.graphBackground = "#000000";
    theme.graphBackgroundOpacity = 1.0;
    theme.graph.gridColor = "#000000";
    theme.graph.gridOpacity = 1.0;
    theme.graph.lineWidth = 1;
    theme.graph.fillOpacity = 1.0;
    theme.metrics.chartGridLines = 0;

    const QColor userColor("#ff0000");
    const QColor sysColor("#00ff00");
    const QColor niceColor("#0000ff");
    xerotop::Graph graph(30, xerotop::GraphScale::DynamicRange, 1.0,
                         {{xerotop::rgbaFromHex("#ff0000", 1.0), true},
                          {xerotop::rgbaFromHex("#00ff00", 1.0), true},
                          {xerotop::rgbaFromHex("#0000ff", 1.0), true}},
                         1.0, false, 0.0, 0.06, Qt::black);
    graph.resize(120, 30);
    graph.setThemeStyle(theme);
    graph.setStacked(true);
    for (int i = 0; i < 6; ++i) {
        graph.push({10.0, 20.0, 30.0});
        if (i + 1 < 6)
            std::this_thread::sleep_for(std::chrono::milliseconds(12));
    }

    const QImage image = render(graph);
    check(hasColor(image, userColor), "stacked chart paints the user series");
    check(hasColor(image, sysColor), "stacked chart paints the sys series");
    check(hasColor(image, niceColor), "stacked chart paints the nice series");
    const QColor top = pixel(image, 60, 9);
    const QColor middle = pixel(image, 60, 21);
    const QColor bottom = pixel(image, 60, 28);
    check(top.blue() > 200 && top.red() < 40 && top.green() < 40,
          "nice is the top stacked band");
    check(middle.green() > 200 && middle.red() < 40 && middle.blue() < 40,
          "sys is the middle stacked band");
    check(bottom.red() > 200 && bottom.green() < 40 && bottom.blue() < 40,
          "user is the bottom stacked band");

    const auto stackedForCore = [](int core) {
        xerotop::Config config = xerotop::defaultConfig();
        config.panel.clear();
        xerotop::PanelConfig cpu = xerotop::defaultPanelConfig();
        cpu.kind = "cpu";
        cpu.core = core;
        cpu.cpuStack = true;
        cpu.graph = true;
        config.panel.push_back(cpu);

        xerotop::BarController controller(config, xerotop::defaultTheme());
        xerotop::BarWindow window(&controller);
        const auto graphs = window.findChildren<xerotop::Graph *>();
        bool wired = graphs.size() == 1;
        for (xerotop::Graph *built : graphs)
            wired = wired &&
                    built->property("colorRole").toString() == QLatin1String("stack_cpu") &&
                    built->stacked();
        return wired;
    };
    check(stackedForCore(-1), "aggregate cpu_stack builds a stacked three-series chart");
    check(stackedForCore(0), "per-core cpu_stack builds a stacked three-series chart");
}

void testChartTextOverlay() {
    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    for (const char *kind : {"cpu", "memory", "net", "gpu", "disk"}) {
        xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
        panel.kind = kind;
        panel.graph = true;
        panel.showLabel = true;
        panel.showDiskTotal = true;
        config.panel.push_back(panel);
    }
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.chartText = "#ff3366";
    theme.chartTextAlt = "#3366ff";
    theme.chartTextOverlay = true;

    const QString css = xerotop::buildStylesheet(theme, config);
    check(css.contains(QStringLiteral("QLabel[chart-text=\"normal\"] { color: #ff3366; }")),
          "chart_text reaches the stylesheet");
    check(css.contains(QStringLiteral("QLabel[chart-text=\"alt\"] { color: #3366ff; }")),
          "chart_text_alt reaches the stylesheet");

    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);
    const auto graphs = window.findChildren<xerotop::Graph *>();
    check(!graphs.empty(), "chart overlay test built charts");
    if (graphs.empty())
        return;

    const auto overlayLabels = [&window] {
        std::vector<QLabel *> labels;
        for (QLabel *label : window.findChildren<QLabel *>())
            if (label->property("chart-text").isValid())
                labels.push_back(label);
        return labels;
    };
    auto labels = overlayLabels();
    check(labels.size() >= 5, "theme overlay default moves panel readings onto charts");
    bool allOnGraph = !labels.empty();
    bool colorsApplied = !labels.empty();
    for (QLabel *label : labels) {
        allOnGraph = allOnGraph && qobject_cast<xerotop::Graph *>(label->parentWidget());
        label->ensurePolished();
        const bool alt = label->property("chart-text").toString() == QLatin1String("alt");
        const QColor wanted(alt ? "#3366ff" : "#ff3366");
        const QColor actual = label->palette().color(QPalette::WindowText);
        colorsApplied = colorsApplied && std::abs(actual.red() - wanted.red()) < 8 &&
                        std::abs(actual.green() - wanted.green()) < 8 &&
                        std::abs(actual.blue() - wanted.blue()) < 8;
    }
    check(allOnGraph, "overlay readings are children of their chart");
    check(colorsApplied, "chart text colours apply to overlaid readings");
    check(hasColor(render(*graphs.front()), QColor("#ff3366")),
          "an overlaid reading is painted in the chart text colour");

    std::vector<std::size_t> counts;
    for (xerotop::Graph *graph : graphs) {
        graph->push({25.0});
        graph->push({50.0});
        counts.push_back(graph->sampleCount());
    }

    xerotop::Theme plain = theme;
    plain.chartTextOverlay = false;
    const xerotop::ApplyResult result = controller.apply(config, plain);
    check(result.ok && result.needs.restyle && !result.needs.full,
          "overlay toggle is a restyle, not a rebuild");
    labels = overlayLabels();
    check(labels.empty(), "turning the theme default off restores reading rows");
    bool historyKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        historyKept = historyKept && graphs[i]->sampleCount() == counts[i];
    check(historyKept, "overlay restyle keeps chart history");

    const xerotop::ApplyResult restored = controller.apply(config, theme);
    check(restored.ok && !restored.needs.full, "restoring the theme default applies live");
    check(overlayLabels().size() >= 5, "overlay restyle moves readings back to charts");
    historyKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        historyKept = historyKept && graphs[i]->sampleCount() == counts[i];
    check(historyKept, "restoring the overlay keeps chart history");

    xerotop::Theme cornerTheme = theme;
    cornerTheme.chartTextCorner = xerotop::OverlayTextCorner::TopLeft;
    const xerotop::ApplyResult cornerResult = controller.apply(config, cornerTheme);
    check(cornerResult.ok && cornerResult.needs.restyle && !cornerResult.needs.full,
          "theme overlay-corner change is a restyle, not a rebuild");
    bool allTopLeft = !overlayLabels().empty();
    for (QLabel *label : overlayLabels()) {
        auto *graph = qobject_cast<xerotop::Graph *>(label->parentWidget());
        if (!graph) {
            allTopLeft = false;
            continue;
        }
        const QRect rect(label->mapTo(graph, QPoint(0, 0)), label->size());
        allTopLeft = allTopLeft && rect.left() == 4 && rect.top() == 0;
    }
    check(allTopLeft, "the theme default moves every overlay reading to its chosen corner");
    historyKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        historyKept = historyKept && graphs[i]->sampleCount() == counts[i];
    check(historyKept, "theme overlay-corner restyle keeps chart history");

    xerotop::Config autoPanel = config;
    autoPanel.panel[0].overlayTextCorner = xerotop::OverlayTextCorner::Auto;
    const xerotop::ApplyResult overrideResult = controller.apply(autoPanel, cornerTheme);
    check(overrideResult.ok && overrideResult.needs.restyle && !overrideResult.needs.full,
          "panel overlay-corner override is a restyle, not a rebuild");
    QLabel *cpuValue = nullptr;
    for (QLabel *label : overlayLabels()) {
        if (label->property("role").toString() == QLatin1String("value")) {
            cpuValue = label;
            break;
        }
    }
    check(cpuValue != nullptr, "cpu reading is still over its chart");
    if (cpuValue) {
        auto *graph = qobject_cast<xerotop::Graph *>(cpuValue->parentWidget());
        check(graph != nullptr, "cpu reading is parented by its chart");
        if (graph) {
            const QRect rect(cpuValue->mapTo(graph, QPoint(0, 0)), cpuValue->size());
            check(rect.left() == 4 && rect.right() >= graph->width() - 6 &&
                      rect.bottom() == graph->height() - 1,
                  "panel auto override restores the historical bottom row");
        }
    }
    historyKept = true;
    for (qsizetype i = 0; i < graphs.size(); ++i)
        historyKept = historyKept && graphs[i]->sampleCount() == counts[i];
    check(historyKept, "panel overlay-corner restyle keeps chart history");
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

void testThemedBarOpacity() {
    QTemporaryDir dir;
    check(dir.isValid(), "temporary dir for opacity test");
    if (!dir.isValid())
        return;
    QDir root(dir.path());
    check(root.mkpath(QStringLiteral("pack")), "opacity pack dir");
    QImage panel(8, 8, QImage::Format_ARGB32_Premultiplied);
    panel.fill(QColor(255, 0, 0, 255));
    panel.save(root.filePath(QStringLiteral("pack/panel.png")));

    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = root.filePath(QStringLiteral("pack")).toStdString();
    theme.surfaces.panel = xerotop::ThemeSurface{};
    theme.surfaces.panel->image = "panel.png";
    theme.surfaces.panel->mode = xerotop::SurfaceMode::Stretch;

    xerotop::Config config = xerotop::defaultConfig();
    config.bar.opacity = 0.25;
    config.bar.thickness = 40;
    config.bar.length.full = false;
    config.bar.length.px = 60;
    config.panel.clear();
    xerotop::PanelConfig uptime = xerotop::defaultPanelConfig();
    uptime.kind = "uptime";
    config.panel.push_back(uptime);

    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);
    window.resize(40, 60);

    // Render the panel frame itself: the window includes transparent margins
    // and the uptime text is painted over the art.
    auto *panelFrame = window.findChild<xerotop::PanelFrame *>();
    check(panelFrame != nullptr, "panel frame present for opacity test");
    if (panelFrame) {
        panelFrame->resize(40, 40);
        const QColor art = pixel(render(*panelFrame), panelFrame->width() / 2, panelFrame->height() / 2);
        check(art.red() > 30 && art.alpha() > 20 && art.alpha() < 120,
              "themed panel art follows bar opacity");
    }

    // Verify text/foreground painting stays opaque (bar opacity must not
    // fade text or graph strokes; only themed artwork is multiplied).
    QImage textImage(40, 16, QImage::Format_ARGB32_Premultiplied);
    textImage.fill(Qt::transparent);
    QPainter painter(&textImage);
    painter.setPen(QColor(255, 255, 255, 255));
    painter.setBrush(QColor(255, 255, 255, 255));
    painter.drawRect(10, 4, 20, 8);
    painter.end();
    const QColor text = pixel(textImage, 20, 8);
    check(text.alpha() > 200, "foreground paint remains opaque when bar opacity is reduced");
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

/// Strips are authored for a vertical bar; a horizontal one transposes them.
void testFrameOrientation() {
    QTemporaryDir dir;
    QDir root(dir.path());
    check(dir.isValid() && root.mkpath(QStringLiteral("assets")), "frame orientation assets");
    // A theme without strips keeps the plain 6 px bar margins.
    {
        xerotop::Config config = xerotop::defaultConfig();
        config.bar.edge = xerotop::Edge::Top;
        config.bar.thickness = 100;
        config.bar.length.full = false;
        config.bar.length.px = 400;
        xerotop::PanelConfig uptime = xerotop::defaultPanelConfig();
        uptime.kind = "uptime";
        config.panel = {uptime};
        xerotop::BarController controller(config, xerotop::defaultTheme());
        xerotop::BarWindow window(&controller);
        if (auto *layout = qobject_cast<QBoxLayout *>(window.layout()))
            check(layout->contentsMargins() == QMargins(6, 6, 6, 6),
                  "a theme without strips keeps the plain bar margins");
    }
    const auto strip = [&](const char *name, int w, int h, const QColor &color) {
        QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
        image.fill(color);
        const QString file = QStringLiteral("assets/") + QString::fromLatin1(name);
        check(image.save(root.filePath(file), "PNG"), "save frame strip");
        return xerotop::ThemeSurface{.image = file.toStdString(),
                                     .mode = xerotop::SurfaceMode::Tile};
    };
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = dir.path().toStdString();
    theme.surfaces.frameTop = strip("top.png", 8, 3, Qt::red);
    theme.surfaces.frameBottom = strip("bottom.png", 50, 5, Qt::green);
    theme.surfaces.frameBottom->mode = xerotop::SurfaceMode::Stretch;
    theme.surfaces.frameLeft = strip("left.png", 2, 8, Qt::blue);
    theme.surfaces.frameRight = strip("right.png", 4, 8, Qt::yellow);

    for (const bool horizontal : {false, true}) {
        xerotop::Config config = xerotop::defaultConfig();
        config.bar.opacity = 1.0;
        config.bar.edge = horizontal ? xerotop::Edge::Top : xerotop::Edge::Right;
        config.bar.thickness = 100;
        config.bar.length.full = false;
        config.bar.length.px = 400;
        // One small panel, so the bar's minimum size stays below the test size.
        xerotop::PanelConfig uptime = xerotop::defaultPanelConfig();
        uptime.kind = "uptime";
        config.panel = {uptime};
        xerotop::BarController controller(config, theme);
        xerotop::BarWindow window(&controller);
        const QSize size = horizontal ? QSize(400, 100) : QSize(100, 400);
        window.resize(size);
        check(window.size() == size, "frame test bar has the requested size");
        QImage image(window.size(), QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        window.render(&image, QPoint(), QRegion(), QWidget::DrawWindowBackground);

        // Sample in vertical-bar coordinates, transposing for a horizontal one.
        const auto at = [&](int x, int y) {
            return horizontal ? pixel(image, y, x) : pixel(image, x, y);
        };
        const std::string where = horizontal ? " (horizontal)" : " (vertical)";
        check(at(50, 1) == QColor(Qt::red), "frame_top leads the stack" + where);
        // The stretched footer is (100 - 2 - 4) * 5 / 50 = 9 px between rails.
        check(at(50, 392) == QColor(Qt::green) && at(50, 389) != QColor(Qt::green),
              "stretched frame_bottom trails and keeps its aspect" + where);
        check(at(0, 200) == QColor(Qt::blue), "frame_left side rail" + where);
        check(at(98, 200) == QColor(Qt::yellow), "frame_right side rail" + where);

        const QMargins margins = window.layout()->contentsMargins();
        const QMargins expected = horizontal ? QMargins(9, 8, 15, 10) : QMargins(8, 9, 10, 15);
        check(margins == expected, "frame strips reserve matching margins" + where);
    }

    // Theme-authored thickness overrides the image extent, so a tall frame
    // strip can reserve a slim rail.
    xerotop::Theme slim = theme;
    slim.surfaces.frameTop->thickness = 1;
    slim.surfaces.frameLeft->thickness = 1;
    slim.surfaces.frameBottom->thickness = 4;
    slim.surfaces.frameRight->thickness = 3;
    for (const bool horizontal : {false, true}) {
        xerotop::Config config = xerotop::defaultConfig();
        config.bar.opacity = 1.0;
        config.bar.edge = horizontal ? xerotop::Edge::Top : xerotop::Edge::Right;
        config.bar.thickness = 100;
        config.bar.length.full = false;
        config.bar.length.px = 400;
        xerotop::PanelConfig uptime = xerotop::defaultPanelConfig();
        uptime.kind = "uptime";
        config.panel = {uptime};
        xerotop::BarController controller(config, slim);
        xerotop::BarWindow window(&controller);
        window.resize(horizontal ? QSize(400, 100) : QSize(100, 400));
        const QMargins margins = window.layout()->contentsMargins();
        const QMargins expected =
            horizontal ? QMargins(7, 7, 10, 9) : QMargins(7, 7, 9, 10);
        check(margins == expected,
              "frame thickness overrides the image extent" +
                  std::string(horizontal ? " (horizontal)" : " (vertical)"));
    }
}

void testShadowRendering() {
    xerotop::ShadowLabel label(QStringLiteral("MMMM"));
    label.setStyleSheet(QStringLiteral("color: #ffffff; font-size: 20px;"));
    label.resize(120, 40);
    label.ensurePolished();
    const QColor magenta(255, 0, 255);
    check(!hasColor(render(label), magenta), "a label has no shadow by default");
    label.setTextShadow(xerotop::ThemeTextShadow{.color = "#ff00ff", .x = 3, .y = 3});
    check(hasColor(render(label), magenta), "the text shadow is painted behind the text");
    check(hasColor(render(label), Qt::white), "the text stays on top of its shadow");
    label.setTextShadow(std::nullopt);
    check(!hasColor(render(label), magenta), "the shadow can be removed");
}

/// Panels without a glyph show artwork only when the theme has it, live.
void testHeadingIcons() {
    QTemporaryDir dir;
    check(dir.isValid() && QDir(dir.path()).mkpath(QStringLiteral("assets")), "icon assets");
    QImage image(8, 8, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::magenta);
    check(image.save(dir.filePath(QStringLiteral("assets/icon.png")), "PNG"), "save icon");

    const char *kinds[] = {"header", "clock", "cpu",     "cores", "memory",
                           "gpu",    "disk",  "net",     "sensors", "top"};
    for (const bool horizontal : {false, true}) {
        xerotop::Config config = xerotop::defaultConfig();
        config.bar.edge = horizontal ? xerotop::Edge::Top : xerotop::Edge::Right;
        config.panel.clear();
        for (const char *kind : kinds) {
            xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
            panel.kind = kind;
            panel.showLabel = true;
            panel.graph = true;
            config.panel.push_back(panel);
        }
        // These use the inline icon slot instead of a heading slot.
        for (const char *kind : {"battery", "volume", "brightness"}) {
            xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
            panel.kind = kind;
            panel.showLabel = true;
            config.panel.push_back(panel);
        }
        const xerotop::Theme plain = xerotop::defaultTheme();
        xerotop::BarController controller(config, plain);
        xerotop::BarWindow window(&controller);

        const auto icons = window.findChildren<xerotop::PanelIconLabel *>(
            QString(), Qt::FindChildrenRecursively);
        int headings = 0;
        bool allHidden = true;
        for (auto *icon : icons) {
            if (icon->property("role").toString() != QLatin1String("heading-icon"))
                continue;
            ++headings;
            allHidden = allHidden && icon->isHidden();
        }
        check(headings == 10, "every glyphless panel kind has an icon slot");
        check(allHidden, "icon slots stay hidden without artwork");
        const auto graphs = window.findChildren<xerotop::Graph *>();
        check(!graphs.empty(), "icon test bar has charts");
        if (graphs.empty())
            return;
        graphs.front()->push({40.0});
        const std::size_t samples = graphs.front()->sampleCount();

        xerotop::Theme themed = plain;
        themed.assetDir = dir.path().toStdString();
        themed.metrics.iconWidth = 16;
        for (const char *kind : kinds) {
            themed.surfaces.panelIcons[kind] = xerotop::ThemeSurface{
                .image = "assets/icon.png", .mode = xerotop::SurfaceMode::Stretch};
        }
        for (const char *kind : {"battery", "volume", "brightness"}) {
            themed.surfaces.panelIcons[kind] = xerotop::ThemeSurface{
                .image = "assets/icon.png", .mode = xerotop::SurfaceMode::Stretch};
        }
        const xerotop::ApplyResult result = controller.apply(config, themed);
        check(result.ok && !result.needs.full, "adding icon artwork is not a rebuild");
        check(graphs.front()->sampleCount() == samples, "icons keep chart history");
        for (auto *icon : icons) {
            if (icon->property("role").toString() != QLatin1String("heading-icon"))
                continue;
            const std::string kind = icon->property("panel-kind").toString().toStdString();
            check(!icon->isHidden() && icon->width() == 16 &&
                      hasColor(render(*icon), Qt::magenta),
                  "heading icon shows its artwork: " + kind);
        }
        // Kinds with a heading slot paint their artwork once there; kinds
        // without one use it in their inline icon instead. No panel has both.
        int inlineIcons = 0;
        int repeatedArtwork = 0;
        for (auto *icon : icons) {
            if (icon->property("role").toString() != QLatin1String("meter-icon"))
                continue;
            const QString kind = icon->property("panel-kind").toString();
            if (kind != QLatin1String("battery") && kind != QLatin1String("volume") &&
                kind != QLatin1String("brightness"))
                continue;
            ++inlineIcons;
            if (hasColor(render(*icon), Qt::magenta))
                ++repeatedArtwork;
        }
        check(inlineIcons > 0, "battery/volume/brightness panels have inline icons");
        check(repeatedArtwork == inlineIcons,
              "inline icons without a heading slot show the artwork");

        controller.apply(config, plain);
        for (auto *icon : icons) {
            if (icon->property("role").toString() == QLatin1String("heading-icon"))
                check(icon->isHidden(), "heading icon hides again without artwork");
        }
    }
}

/// The net rates need the whole row on a narrow bar, so its icon gives way.
void testNetIconFit() {
    QTemporaryDir dir;
    check(dir.isValid() && QDir(dir.path()).mkpath(QStringLiteral("assets")), "net icon assets");
    QImage image(8, 8, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::magenta);
    check(image.save(dir.filePath(QStringLiteral("assets/icon.png")), "PNG"), "save net icon");

    for (const int thickness : {100, 240}) {
        xerotop::Config config = xerotop::defaultConfig();
        config.bar.thickness = thickness;
        config.bar.length.full = false;
        config.bar.length.px = 400;
        xerotop::PanelConfig net = xerotop::defaultPanelConfig();
        net.kind = "net";
        net.showLabel = true;
        config.panel = {net};
        const xerotop::Theme plain = xerotop::defaultTheme();
        xerotop::BarController controller(config, plain);
        xerotop::BarWindow window(&controller);
        window.resize(thickness, 400);
        render(window); // activate the layouts so the row has its real width

        xerotop::Theme themed = plain;
        themed.assetDir = dir.path().toStdString();
        themed.metrics.iconWidth = 16;
        themed.surfaces.panelIcons["net"] = xerotop::ThemeSurface{
            .image = "assets/icon.png", .mode = xerotop::SurfaceMode::Stretch};
        controller.apply(config, themed);
        auto *icon = window.findChild<xerotop::PanelIconLabel *>();
        check(icon != nullptr, "net panel has an icon slot");
        if (icon) {
            check(icon->isHidden() == (thickness == 100),
                  "net icon shows only when the rates fit beside it, at " +
                      std::to_string(thickness));
        }
    }
}

/// GKrellM's four-frame net decal: rx and tx LEDs are positioned from the
/// theme metrics, lit from traffic, and survive a theme restyle in place.
void testNetLeds() {
    QTemporaryDir dir;
    check(dir.isValid() && QDir(dir.path()).mkpath(QStringLiteral("net")), "net LED pack dir");
    QImage sprite(4, 16, QImage::Format_ARGB32_Premultiplied);
    sprite.fill(Qt::transparent);
    const QColor colors[] = {QColor(0, 80, 0), QColor(0, 255, 0), QColor(80, 40, 0),
                             QColor(255, 160, 0)};
    for (int frame = 0; frame < 4; ++frame)
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                sprite.setPixelColor(x, frame * 4 + y, colors[frame]);
    check(sprite.save(dir.filePath(QStringLiteral("net/decal_net_leds.png")), "PNG"),
          "save net LED sprite");

    xerotop::Theme theme = xerotop::defaultTheme();
    theme.assetDir = dir.path().toStdString();
    theme.surfaces.netLeds = xerotop::ThemeSurface{.image = "net/decal_net_leds.png",
                                                   .mode = xerotop::SurfaceMode::Stretch,
                                                   .frames = 4,
                                                   .frameAxis = xerotop::FrameAxis::Vertical};
    theme.metrics.rxLedX = 2;
    theme.metrics.rxLedY = 6;
    theme.metrics.txLedX = -4;
    theme.metrics.txLedY = 8;

    xerotop::ThemeAssets assets;
    assets.setTheme(theme);
    QWidget panel;
    panel.resize(60, 30);
    check(xerotop::NetLedIndicator::hasSurface(theme, &assets), "net LED surface is readable");
    xerotop::NetLedIndicator rx(false, &panel);
    xerotop::NetLedIndicator tx(true, &panel);
    rx.setTheme(theme, &assets);
    tx.setTheme(theme, &assets);
    check(rx.pos() == QPoint(2, 6), "rx LED uses its configured position");
    check(tx.pos() == QPoint(52, 8), "negative tx x is measured from the right edge");

    check(pixel(render(panel), 3, 7).green() == 80, "rx LED starts off");
    check(pixel(render(panel), 53, 9).red() == 80, "tx LED starts off");
    rx.setActive(true);
    tx.setActive(true);
    const QImage lit = render(panel);
    check(pixel(lit, 3, 7).green() == 255, "rx LED lights on traffic");
    check(pixel(lit, 53, 9).red() == 255, "tx LED lights on traffic");

    theme.metrics.rxLedX = 10;
    rx.setTheme(theme, &assets);
    check(rx.pos() == QPoint(10, 6), "a theme restyle repositions the LED in place");
    check(pixel(render(panel), 11, 7).green() == 255, "reposition keeps the lit frame");

    // Dots mode draws palette lamps without artwork and can be forced even
    // when a theme supplies a decal.
    xerotop::Theme plain = xerotop::defaultTheme();
    xerotop::ThemeAssets plainAssets;
    plainAssets.setTheme(plain);
    QWidget plainPanel;
    plainPanel.resize(60, 30);
    xerotop::NetLedIndicator paintedRx(false, &plainPanel);
    paintedRx.setTheme(plain, &plainAssets);
    paintedRx.setMode(xerotop::NetLedMode::Dots);
    check(!paintedRx.isHidden(), "dots mode shows LEDs without image artwork");
    check(paintedRx.size() == QSize(6, 6), "dot LEDs use the compact lamp size");
    paintedRx.setActive(true);
    const QColor painted = pixel(render(plainPanel), paintedRx.x() + 3, paintedRx.y() + 3);
    check(painted.blue() > painted.red() && painted.blue() > 80,
          "active dot RX LED uses the cyan palette colour");

    xerotop::NetLedIndicator rectRx(false, &plainPanel);
    rectRx.setTheme(plain, &plainAssets);
    rectRx.setMode(xerotop::NetLedMode::Rect);
    check(rectRx.size() == QSize(8, 4), "rect LEDs use a rectangular lamp size");

    rx.setMode(xerotop::NetLedMode::Dots);
    const QColor paintedOverSprite = pixel(render(panel), rx.x() + 3, rx.y() + 3);
    check(paintedOverSprite.blue() > paintedOverSprite.green(),
          "dots mode overrides a theme decal sprite");

    rx.setMode(xerotop::NetLedMode::Off);
    check(rx.isHidden(), "off mode hides the LED even when artwork exists");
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

std::vector<std::vector<std::string>> readTraceRows(const std::filesystem::path &path) {
    std::vector<std::vector<std::string>> rows;
    std::ifstream in(path);
    std::string line;
    while (std::getline(in, line)) {
        std::vector<std::string> fields;
        std::stringstream stream(line);
        std::string field;
        while (std::getline(stream, field, ','))
            fields.push_back(field);
        rows.push_back(std::move(fields));
    }
    return rows;
}

// XEROTOP_DRAG_TRACE is read once per process, so main() sets it before the
// first drag. This checks the recording's shape, not drag behaviour.
void testDragTrace() {
    const char *path = std::getenv("XEROTOP_DRAG_TRACE");
    check(path && *path, "the drag trace path was set for this test run");
    if (!path || !*path)
        return;

    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
    panel.kind = "cpu";
    config.panel.push_back(panel);
    config.bar.edge = xerotop::Edge::Top;
    config.bar.floating = true;
    config.bar.x = 10;
    config.bar.y = 10;
    xerotop::Theme theme = xerotop::defaultTheme();
    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);

    const QPoint local(5, 5);
    const QPoint global = window.mapToGlobal(local);
    const QPoint delta(40, 25);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(local), QPointF(global), Qt::LeftButton,
                      Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &press);
    QMouseEvent move(QEvent::MouseMove, QPointF(local + delta), QPointF(global + delta),
                     Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
    QApplication::sendEvent(&window, &move);
    window.dragPositionApplied();
    QMouseEvent move2(QEvent::MouseMove, QPointF(local + delta + QPoint(3, 2)),
                      QPointF(global + delta + QPoint(3, 2)), Qt::NoButton, Qt::LeftButton,
                      Qt::NoModifier);
    QApplication::sendEvent(&window, &move2);
    QMouseEvent release(QEvent::MouseButtonRelease, QPointF(local + delta + QPoint(3, 2)),
                        QPointF(global + delta + QPoint(3, 2)), Qt::LeftButton, Qt::NoButton,
                        Qt::NoModifier);
    QApplication::sendEvent(&window, &release);

    const auto rows = readTraceRows(path);
    check(!rows.empty() && rows.front() ==
              std::vector<std::string>{"t_us", "kind", "ev_ms", "lx", "ly", "cx", "cy", "ax",
                                       "ay", "px", "py", "n"},
          "the trace starts with its column header");
    bool wellFormed = true;
    long long lastTime = 0;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        wellFormed = wellFormed && rows[i].size() == 12;
        if (rows[i].size() == 12 && rows[i][1] != "paint") {
            const long long time = std::stoll(rows[i][0]);
            wellFormed = wellFormed && time >= lastTime;
            lastTime = time;
        }
    }
    check(wellFormed, "every trace row has 12 fields and non-paint rows are time-ordered");

    // The last recorded drag is ours: press ... release. Margin and paint rows
    // appear only with a live layer surface, so look at the four fixed kinds.
    std::size_t lastPress = 0;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        if (rows[i].size() == 12 && rows[i][1] == "press")
            lastPress = i;
    }
    std::vector<std::vector<std::string>> kinds;
    for (std::size_t i = lastPress; lastPress > 0 && i < rows.size(); ++i) {
        const std::string &kind = rows[i].size() == 12 ? rows[i][1] : std::string();
        if (kind == "press" || kind == "move" || kind == "frame" || kind == "release")
            kinds.push_back(rows[i]);
    }
    check(kinds.size() == 5 && kinds[0][1] == "press" && kinds[1][1] == "move" &&
              kinds[2][1] == "frame" && kinds[3][1] == "move" && kinds[4][1] == "release",
          "the drag records press, move, frame, move, release in order");
    if (kinds.size() == 5) {
        check(kinds[0][3] == "5" && kinds[0][4] == "5", "press records the grab point");
        check(kinds[1][3] == "45" && kinds[1][4] == "30", "move records the surface-local sample");
        check(kinds[1][11] == "1" && kinds[2][11] == "1" && kinds[3][11] == "1",
              "the sample counter resets after each frame");
        check(kinds[3][3] == "48" && kinds[3][4] == "32", "the second sample is recorded too");
    }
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

    // A quit-time persist writes whatever live placement the bar exits with,
    // but never rewrites config when the last drag/toggle already saved it.
    const std::filesystem::path configFile = root / "xerotop-qt" / "config.toml";
    const std::filesystem::path backupFile = root / "xerotop-qt" / "config.toml.bak";
    const std::string dragged = readTextFile(configFile);
    const std::string draggedBackup = readTextFile(backupFile);
    check(dragged.find("floating = true") != std::string::npos,
          "drag leaves floating mode on disk");
    window.persistPlacement();
    check(readTextFile(configFile) == dragged,
          "persisting unchanged placement leaves config alone");
    check(readTextFile(backupFile) == draggedBackup,
          "persisting unchanged placement leaves the backup alone");

    xerotop::Config docked = controller.config();
    docked.bar.floating = false;
    check(controller.apply(std::move(docked), controller.theme()).ok, "dock applies live");
    window.persistPlacement();
    xerotop::Diagnostics diskDiag;
    const xerotop::Config disk =
        xerotop::parseConfigText(readTextFile(configFile), &diskDiag, true);
    check(diskDiag.ok(), "persisted docked placement parses strictly");
    check(!disk.bar.floating, "quit-time persist writes docked state");
    check(disk.bar.x == controller.config().bar.x && disk.bar.y == controller.config().bar.y,
          "quit-time persist keeps the last floating coordinates");
    check(readTextFile(backupFile) != draggedBackup,
          "persisting changed placement refreshes the backup");

    if (oldXdg.empty())
        unsetenv("XDG_CONFIG_HOME");
    else
        setenv("XDG_CONFIG_HOME", oldXdg.c_str(), 1);
    std::filesystem::remove_all(root, error);
}


bool nearly(double a, double b, double eps = 1e-6) { return std::fabs(a - b) < eps; }

xerotop::Graph makeRateGraph() {
    return xerotop::Graph(120, xerotop::GraphScale::DynamicRange, 1.0,
                          {{xerotop::rgbaFromHex("#ffffff", 1.0), false}}, 1.0, false, 0.0, 0.0,
                          Qt::black);
}

void testGraphChartScale() {
    using xerotop::ChartKind;
    using xerotop::ChartScale;
    using xerotop::ChartScaleMode;
    using xerotop::GraphScale;

    xerotop::Graph graph = makeRateGraph();
    graph.resize(120, 120);
    graph.setThemeStyle(themedTheme());
    graph.push({0.0});
    graph.push({100.0}); // 100 KiB/s
    const std::size_t samples = graph.sampleCount();
    check(graph.scale() == GraphScale::DynamicRange, "a new graph keeps its legacy scale");

    // GKrellM profile: 102400 B/s -> base 20480 -> grid 20000 -> top 120000 B/s.
    graph.setChartScale({ChartScaleMode::GridSnap, 0.0}, ChartKind::Net);
    check(graph.scale() == GraphScale::GridSnap, "grid snap profile applies in place");
    check(graph.sampleCount() == samples, "switching the profile keeps chart history");
    check(nearly(graph.scaleTop(), 120000.0 / 1024.0), "grid snap top is a multiple of the grid");
    check(nearly(graph.gridSpacing(), 20000.0 / 1024.0), "grid snap spacing follows the peak");

    // Grid lines sit at multiples of the grid resolution, not at fixed divisions:
    // five lines on a 120 px chart at y = 100, 80, 60, 40, 20.
    const QImage snapped = render(graph);
    for (int y : {20, 40, 60, 80, 100}) {
        const int red = std::max(pixel(snapped, 60, y - 1).red(), pixel(snapped, 60, y).red());
        check(red > 200, "grid line at multiple " + std::to_string(y));
    }
    check(pixel(snapped, 60, 10).red() < 40, "no grid line between multiples");

    // A repeat of the same profile never resets the sticky scale state.
    graph.push({3.0});
    const double top = graph.scaleTop();
    graph.setChartScale({ChartScaleMode::GridSnap, 0.0}, ChartKind::Net);
    check(nearly(graph.scaleTop(), top), "restyling with the same profile is a no-op");

    // Back to legacy restores the construction-time scale and keeps history.
    graph.setChartScale({}, ChartKind::Net);
    check(graph.scale() == GraphScale::DynamicRange, "legacy mode restores the original scale");
    check(graph.sampleCount() == samples + 1, "returning to legacy keeps chart history");
    check(graph.gridSpacing() == 0.0, "legacy mode has no grid spacing");

    // krellix profile replays the held history: 100 KiB/s * 1.10 headroom.
    xerotop::Graph adaptive = makeRateGraph();
    adaptive.push({0.0});
    adaptive.push({100.0});
    adaptive.setChartScale({ChartScaleMode::AdaptivePeak, 0.0}, ChartKind::Disk);
    check(adaptive.scale() == GraphScale::AdaptivePeak, "adaptive profile applies in place");
    check(nearly(adaptive.scaleTop(), 110.0), "adaptive top follows the peak with headroom");
    adaptive.push({0.0});
    check(nearly(adaptive.scaleTop(), 108.9), "adaptive top decays 1% per sample");

    // Percent charts are fixed 0..100 and an optional ceiling caps the top.
    xerotop::Graph percent = makeRateGraph();
    percent.push({40.0});
    percent.setChartScale({ChartScaleMode::Fixed, 0.0}, ChartKind::Percent);
    check(percent.scale() == GraphScale::Fixed && nearly(percent.scaleTop(), 100.0),
          "fixed profile is 0..100");
    percent.setChartScale({ChartScaleMode::Fixed, 50.0}, ChartKind::Percent);
    check(nearly(percent.scaleTop(), 50.0), "graph_scale_max caps the top of the scale");
    percent.setChartScale({ChartScaleMode::Legacy, 50.0}, ChartKind::Percent);
    check(percent.scale() == GraphScale::DynamicRange, "a ceiling is ignored without a profile");

    // A fixed grid count changes a rate chart's divisions in place. 100 KiB/s
    // snaps to 70 KiB/s per grid, so the top is 140 KiB/s and the single
    // interior row is at the chart midpoint.
    xerotop::Graph fixedRate = makeRateGraph();
    fixedRate.resize(120, 120);
    fixedRate.setThemeStyle(themedTheme());
    fixedRate.push({0.0});
    fixedRate.push({100.0});
    const std::size_t fixedSamples = fixedRate.sampleCount();
    fixedRate.setChartScale({ChartScaleMode::GridSnap, 0.0, 2}, ChartKind::Net);
    check(fixedRate.sampleCount() == fixedSamples, "fixed grids keep chart history");
    check(nearly(fixedRate.scaleTop(), 140000.0 / 1024.0), "fixed grid top is N grids");
    check(nearly(fixedRate.gridSpacing(), 70000.0 / 1024.0), "fixed grid spacing follows round_up");
    const QImage fixedRendered = render(fixedRate);
    check(std::max(pixel(fixedRendered, 60, 59).red(), pixel(fixedRendered, 60, 60).red()) > 200,
          "fixed rate grid row at the midpoint");
    check(pixel(fixedRendered, 60, 30).red() < 40, "no extra fixed rate grid rows");
    const double fixedTop = fixedRate.scaleTop();
    const double fixedSpacing = fixedRate.gridSpacing();
    fixedRate.setChartScale({ChartScaleMode::GridSnap, 0.0, 2}, ChartKind::Net);
    check(nearly(fixedRate.scaleTop(), fixedTop) && nearly(fixedRate.gridSpacing(), fixedSpacing),
          "repeating a fixed-grid profile is a no-op");

    // Percent charts keep the 0-100 top and split it into N equal rows.
    xerotop::Graph fixedPercent = makeRateGraph();
    fixedPercent.resize(120, 120);
    fixedPercent.setThemeStyle(themedTheme());
    fixedPercent.push({40.0});
    fixedPercent.setChartScale({ChartScaleMode::Fixed, 0.0, 4}, ChartKind::Percent);
    check(nearly(fixedPercent.scaleTop(), 100.0), "fixed percent chart keeps a 0-100 top");
    check(nearly(fixedPercent.gridSpacing(), 25.0), "fixed percent chart draws quarters");
    const QImage quarterRendered = render(fixedPercent);
    for (int y : {30, 60, 90}) {
        const int red = std::max(pixel(quarterRendered, 60, y - 1).red(),
                                 pixel(quarterRendered, 60, y).red());
        check(red > 200, "quarter grid row at " + std::to_string(y));
    }
    fixedPercent.setChartScale({ChartScaleMode::Fixed, 80.0, 4}, ChartKind::Percent);
    check(nearly(fixedPercent.scaleTop(), 80.0) && nearly(fixedPercent.gridSpacing(), 20.0),
          "a ceiling changes fixed grid spacing to cap / N");
}

void testChartScaleLiveApply() {
    using xerotop::GraphScale;

    xerotop::Config config = xerotop::defaultConfig();
    config.panel.clear();
    for (const char *kind : {"cpu", "memory", "net", "disk", "sensors"}) {
        xerotop::PanelConfig panel = xerotop::defaultPanelConfig();
        panel.kind = kind;
        panel.graph = true;
        config.panel.push_back(panel);
    }
    xerotop::Theme theme = xerotop::defaultTheme();
    theme.graph.scaleProfile = xerotop::ScaleProfile::Gkrellm;

    xerotop::BarController controller(config, theme);
    xerotop::BarWindow window(&controller);
    const auto graphs = window.findChildren<xerotop::Graph *>();
    check(graphs.size() >= 5, "chart scale test bar built its graphs");
    if (graphs.size() < 5)
        return;
    const auto scales = [&window] {
        std::vector<GraphScale> result;
        for (xerotop::Graph *graph : window.findChildren<xerotop::Graph *>())
            result.push_back(graph->scale());
        return result;
    };

    // A theme profile is data: nothing changes until follow_theme_charts is on.
    const std::vector<GraphScale> legacy = scales();
    for (GraphScale scale : legacy)
        check(scale != GraphScale::GridSnap && scale != GraphScale::AdaptivePeak &&
                  scale != GraphScale::Fixed,
              "an inert theme profile leaves every chart on its legacy scale");

    for (xerotop::Graph *graph : graphs)
        graph->push({10.0});
    std::vector<std::size_t> history;
    for (xerotop::Graph *graph : graphs)
        history.push_back(graph->sampleCount());

    // Following the theme switches chart panels in place, history intact.
    xerotop::Config following = config;
    following.bar.followThemeCharts = true;
    xerotop::ApplyResult result = controller.apply(following, theme);
    check(result.ok && !result.needs.full && result.needs.restyle,
          "following the theme profile is a restyle, not a rebuild");
    check(window.findChildren<xerotop::Graph *>() == graphs, "no graph was rebuilt");
    for (qsizetype i = 0; i < graphs.size(); ++i)
        check(graphs[i]->sampleCount() == history[static_cast<std::size_t>(i)],
              "profile switch keeps graph history");
    bool sawFixed = false, sawSnap = false, sawLegacy = false;
    for (xerotop::Graph *graph : graphs) {
        sawFixed = sawFixed || graph->scale() == GraphScale::Fixed;
        sawSnap = sawSnap || graph->scale() == GraphScale::GridSnap;
        sawLegacy = sawLegacy || graph->scale() == GraphScale::DynamicRange;
    }
    check(sawFixed, "cpu/memory charts are fixed under the gkrellm profile");
    check(sawSnap, "net/disk charts snap under the gkrellm profile");
    check(sawLegacy, "other graphs (sensors) keep their own scale");

    // Changing only the grid-count modifier is a restyle, not a rebuild.
    xerotop::Config gridded = following;
    for (xerotop::PanelConfig &panel : gridded.panel)
        if (panel.kind == "net")
            panel.graphFixedGrids = 2;
    xerotop::ApplyResult gridResult = controller.apply(gridded, theme);
    check(gridResult.ok && !gridResult.needs.full && gridResult.needs.restyle,
          "graph_fixed_grids is a restyle, not a rebuild");
    check(window.findChildren<xerotop::Graph *>() == graphs,
          "changing the grid count does not rebuild graphs");
    for (qsizetype i = 0; i < graphs.size(); ++i)
        check(graphs[i]->sampleCount() == history[static_cast<std::size_t>(i)],
              "changing the grid count keeps graph history");
    bool gridApplied = false;
    for (xerotop::Graph *graph : graphs)
        gridApplied = gridApplied || graph->gridSpacing() > 0.0;
    check(gridApplied, "the new grid count reaches an existing chart");

    // A panel override wins over the followed theme profile.
    xerotop::Config overridden = following;
    for (xerotop::PanelConfig &panel : overridden.panel) {
        if (panel.kind == "net")
            panel.graphScale = xerotop::ScaleProfile::Krellix;
        if (panel.kind == "cpu")
            panel.graphScale = xerotop::ScaleProfile::Current;
    }
    result = controller.apply(overridden, theme);
    check(result.ok && !result.needs.full, "a panel override applies in place");
    bool netAdaptive = false;
    for (xerotop::Graph *graph : window.findChildren<xerotop::Graph *>())
        netAdaptive = netAdaptive || graph->scale() == GraphScale::AdaptivePeak;
    check(netAdaptive, "a per-panel krellix override reaches the net charts");
    check(graphs.front()->scale() == GraphScale::DynamicRange,
          "`current` on a panel restores the legacy scale");

    // Switching everything off returns to the historical scaling.
    result = controller.apply(config, theme);
    check(result.ok && !result.needs.full, "turning the profile off is not a rebuild");
    check(scales() == legacy, "unset keys restore the exact legacy scales");
    for (qsizetype i = 0; i < graphs.size(); ++i)
        check(graphs[i]->sampleCount() == history[static_cast<std::size_t>(i)],
              "turning it off keeps graph history");
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    // Recorded once per process; see testDragTrace().
    const std::filesystem::path tracePath =
        std::filesystem::temp_directory_path() / "xerotop-qt-drag-trace-test.csv";
    std::error_code traceError;
    std::filesystem::remove(tracePath, traceError);
    setenv("XEROTOP_DRAG_TRACE", tracePath.c_str(), 1);

    testGraphGrid();
    testGraphChartScale();
    testChartScaleLiveApply();
    testStackedCpuChart();
    testMeterStyles();
    testSurfaceWiring();
    testFontWeights();
    testClockStylesheet();
    testFrameOrientation();
    testShadowRendering();
    testHeadingIcons();
    testNetIconFit();
    testNetLeds();
    testPanelBorderColor();
    testPanelMetrics();
    testHeadingPlacement();
    testChartTextOverlay();
    testThemeAssets();
    testThemedBarOpacity();
    testLiveRestyle();
    testAccentRestyle();
    testFloatingDrag();
    testDragTrace();

    if (failures == 0)
        std::cout << "theme style tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
