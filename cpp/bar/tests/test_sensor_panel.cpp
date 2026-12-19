// Panel layout tests: GTK draws each sensor row as label, level bar, reading,
// trend graph. At 100 px thickness the content is only ~80 px wide, so rows
// must shrink their icons/graphs and tighten spacing instead of letting Qt
// squeeze (and clip) the contents. Everything is built offscreen.

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <QApplication>
#include <QFontMetricsF>
#include <QLabel>
#include <QLayout>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QWidget>

#include "config.h"
#include "panels/panel.h"
#include "panels/panel_util.h"
#include "style.h"
#include "theme.h"
#include "widgets/meter_widgets.h"

namespace {

int failures = 0;

void check(bool condition, const std::string &what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

/// The bar adds 6 px margins on both sides of a panel.
constexpr int barMargins = 12;

struct Built {
    xerotop::Config config;
    xerotop::Theme theme;
    std::optional<xerotop::Panel> panel;
};

std::unique_ptr<Built> buildPanel(const std::string &kind, int thickness,
                                  std::optional<bool> showIcon = std::nullopt,
                                  std::optional<bool> overlayText = std::nullopt,
                                  bool showDiskTotal = false, bool showCapacity = true) {
    auto built = std::make_unique<Built>();
    built->config = xerotop::defaultConfig();
    built->config.panel.clear();
    built->config.bar.thickness = thickness;
    built->theme = xerotop::defaultTheme();

    xerotop::PanelConfig panelConfig;
    panelConfig.kind = kind;
    panelConfig.graph = true;
    panelConfig.showLabel = true;
    panelConfig.overlayText = overlayText;
    panelConfig.showIcon = showIcon;
    panelConfig.showDiskTotal = showDiskTotal;
    panelConfig.showCapacity = showCapacity;

    xerotop::PanelContext context{
        built->config, built->theme, false, true,
        [built = built.get()]() -> const xerotop::Config & { return built->config; }, nullptr,
        nullptr};
    built->panel = xerotop::buildPanel(panelConfig, context);
    return built;
}

/// Activate every layout in the tree (the widgets are never shown, so Qt does
/// not get a chance to run them through the event loop).
void activateLayouts(QWidget *widget) {
    widget->ensurePolished();
    if (QLayout *layout = widget->layout()) {
        // The test has no event loop, so LayoutRequest events are never
        // delivered after a resize; invalidate explicitly.
        layout->invalidate();
        layout->activate();
    }
    for (QWidget *child :
         widget->findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
        child->ensurePolished();
        if (child->layout()) {
            child->layout()->invalidate();
            child->layout()->activate();
        }
        activateLayouts(child);
    }
}

/// Lay a panel out at a bar thickness and return its root widget. The caller
/// keeps the Built owner alive (the panel reads its config/theme).
QWidget *layoutPanel(Built &built, int thickness) {
    if (!built.panel)
        return nullptr;
    built.panel->update();
    QWidget *root = built.panel->widget;
    root->setStyleSheet(xerotop::buildStylesheet(built.theme, built.config));
    const int width = std::max(1, thickness - barMargins);
    const int height = std::max(24, root->sizeHint().height());
    root->resize(width, height);
    activateLayouts(root);
    // Hidden widgets do not receive resize events, so rows re-measure once the
    // layout has given them their real width (the bar's queued relayout does
    // this for the real, visible bar).
    if (built.panel->relayout)
        built.panel->relayout();
    activateLayouts(root);
    return root;
}

bool overlaps(const QRect &a, const QRect &b) { return a.intersects(b); }

QRect rectIn(const QWidget *widget, const QWidget *root) {
    return QRect(widget->mapTo(root, QPoint(0, 0)), widget->size());
}

std::vector<xerotop::Graph *> graphsIn(QWidget *root) {
    std::vector<xerotop::Graph *> graphs;
    for (xerotop::Graph *graph : root->findChildren<xerotop::Graph *>()) {
        if (!graph->isHidden())
            graphs.push_back(graph);
    }
    return graphs;
}

/// A sensor row must keep name, bar, reading and trend graph in that order with
/// no overlap, and its map to the panel must stay inside the panel.
void checkSensorRows(QWidget *root, int thickness, bool expectGraph, int minBarWidth) {
    int checked = 0;
    for (xerotop::Graph *graph : root->findChildren<xerotop::Graph *>()) {
        QWidget *row = graph->parentWidget();
        if (!row)
            continue;
        const bool graphVisible = !graph->isHidden();
        check(graphVisible == expectGraph,
              "graph visibility at " + std::to_string(thickness) + " px");

        xerotop::BarMeter *bar = nullptr;
        for (xerotop::BarMeter *candidate : row->findChildren<xerotop::BarMeter *>())
            bar = candidate;
        QLabel *name = nullptr;
        QLabel *value = nullptr;
        for (QLabel *candidate : row->findChildren<QLabel *>()) {
            const QString role = candidate->property("role").toString();
            if (role == QLatin1String("sub"))
                name = candidate;
            else if (role == QLatin1String("value"))
                value = candidate;
        }
        if (!name || !value)
            continue;

        const QRect rowRect = rectIn(row, root);
        check(QRect(0, 0, root->width(), root->height())
                  .adjusted(-1, -1, 1, 1)
                  .contains(rowRect),
              "sensor row inside the panel at " + std::to_string(thickness) + " px");
        check(name->x() >= 0, "sensor label is inside the row");
        check(!overlaps(rectIn(name, row), rectIn(value, row)),
              "sensor label and reading do not overlap at " + std::to_string(thickness) + " px");

        if (bar) {
            check(!overlaps(rectIn(name, row), rectIn(bar, row)),
                  "sensor label and bar do not overlap at " + std::to_string(thickness) + " px");
            check(!overlaps(rectIn(bar, row), rectIn(value, row)),
                  "sensor bar and reading do not overlap at " + std::to_string(thickness) + " px");
            check(bar->width() >= minBarWidth,
                  "sensor bar keeps a usable width at " + std::to_string(thickness) + " px");
        }
        if (graphVisible) {
            check(!overlaps(rectIn(value, row), rectIn(graph, row)),
                  "sensor graph follows the reading at " + std::to_string(thickness) + " px");
            check(graph->width() <= (thickness <= 100 ? 20 : 32),
                  "sensor graph width at " + std::to_string(thickness) + " px");
        }
        ++checked;
    }
    check(checked > 0, "sensor rows found at " + std::to_string(thickness) + " px");
}

/// No visible part of a panel may extend past the panel root (allow 1 px for
/// rounding).
void checkInsideRoot(QWidget *root, const std::string &kind, int thickness) {
    const QRect bounds = root->rect().adjusted(-1, -1, 1, 1);
    for (QWidget *child : root->findChildren<QWidget *>()) {
        if (child->isHidden())
            continue;
        const QRect rect = rectIn(child, root);
        if (!bounds.contains(rect)) {
            std::cerr << "  " << kind << " at " << thickness << " px: " << child->metaObject()->className()
                      << " " << rect.x() << '+' << rect.width() << " outside " << root->width()
                      << '\n';
        }
        check(bounds.contains(rect), kind + " fits the panel at " + std::to_string(thickness) +
                                         " px");
    }
}

void testSensors() {
    auto wide = buildPanel("sensors", 136);
    check(wide->panel.has_value(), "sensors panel builds");
    if (!wide->panel)
        return;
    QWidget *wideRoot = layoutPanel(*wide, 136);
    checkSensorRows(wideRoot, 136, true, 20);
    checkInsideRoot(wideRoot, "sensors", 136);

    auto narrow = buildPanel("sensors", 100);
    QWidget *narrowRoot = layoutPanel(*narrow, 100);
    checkSensorRows(narrowRoot, 100, true, 10);
    checkInsideRoot(narrowRoot, "sensors", 100);

    // Below ~100 px the graph is hidden first; its history must survive.
    auto tiny = buildPanel("sensors", 60);
    QWidget *tinyRoot = layoutPanel(*tiny, 60);
    checkSensorRows(tinyRoot, 60, false, 8);

    // Move the same panel wide -> narrow -> wide and make sure graph history is
    // untouched by the re-layout.
    const std::vector<xerotop::Graph *> graphs = graphsIn(wideRoot);
    check(!graphs.empty(), "sensor graphs exist");
    if (!graphs.empty()) {
        for (int i = 0; i < 3; ++i)
            graphs.front()->push({42.0});
        const std::size_t samples = graphs.front()->sampleCount();
        check(samples == 3, "sensor graph recorded samples");

        wideRoot->resize(60 - barMargins, wideRoot->height());
        activateLayouts(wideRoot);
        if (wide->panel->relayout)
            wide->panel->relayout();
        activateLayouts(wideRoot);
        check(graphs.front()->isHidden(), "narrowing hides the trend graph");
        check(graphs.front()->sampleCount() == samples,
              "hiding the graph keeps its history");

        wideRoot->resize(136 - barMargins, wideRoot->height());
        activateLayouts(wideRoot);
        if (wide->panel->relayout)
            wide->panel->relayout();
        activateLayouts(wideRoot);
        check(!graphs.front()->isHidden(), "widening shows the graph again");
        check(graphs.front()->sampleCount() == samples,
              "showing the graph again keeps its history");
        checkSensorRows(wideRoot, 136, true, 20);
    }
}

/// The name column is sized from the theme's small font, also after a restyle,
/// so it neither follows the desktop font nor stays at its first width.
void testSensorNameColumn() {
    const auto firstName = [](QWidget *root) -> QLabel * {
        for (QLabel *label : root->findChildren<QLabel *>()) {
            if (label->property("role").toString() == QLatin1String("sub"))
                return label;
        }
        return nullptr;
    };

    auto built = buildPanel("sensors", 200);
    QWidget *root = layoutPanel(*built, 200);
    QLabel *name = root ? firstName(root) : nullptr;
    check(name != nullptr, "sensor name label exists");
    if (!name)
        return;
    const int before = name->width();

    built->theme.fontSmall *= 2;
    layoutPanel(*built, 200);
    check(name->width() > before, "a larger theme font widens the sensor name column");
    check(name->width() >= name->fontMetrics().horizontalAdvance(name->text()),
          "the sensor name fits its column after a restyle");

    // Whole-pixel estimates from another glyph would cut "cpu" and "gpu" short.
    for (int size = 8; size <= 18; ++size) {
        built->theme.fontSmall = size;
        layoutPanel(*built, 200);
        for (QLabel *label : root->findChildren<QLabel *>()) {
            if (label->property("role").toString() != QLatin1String("sub"))
                continue;
            check(label->width() >= QFontMetricsF(label->font()).horizontalAdvance(label->text()),
                  "sensor name is not cut off: " + label->text().toStdString() + " at " +
                      std::to_string(size));
        }
    }
    built->theme.fontSmall = xerotop::defaultTheme().fontSmall;

    const QFont desktopFont = QApplication::font();
    QFont large = desktopFont;
    large.setPixelSize(40);
    QApplication::setFont(large);
    auto other = buildPanel("sensors", 200);
    QWidget *otherRoot = layoutPanel(*other, 200);
    QLabel *otherName = otherRoot ? firstName(otherRoot) : nullptr;
    check(otherName && otherName->width() == before,
          "the desktop font size does not change the sensor name column");
    QApplication::setFont(desktopFont);
}

void testAllPanelsAt100() {
    const char *kinds[] = {"cpu",    "cores",     "memory",  "gpu",   "disk",
                           "net",    "sensors",   "top",     "uptime", "volume",
                           "brightness", "battery", "keyboard", "mail", "weather", "wx"};
    for (const char *kind : kinds) {
        auto built = buildPanel(kind, 100);
        check(built->panel.has_value(), std::string(kind) + " panel builds");
        if (!built->panel)
            continue;
        QWidget *root = layoutPanel(*built, 100);
        checkInsideRoot(root, kind, 100);
    }
}

void testUptimeIcon() {
    const auto roleLabel = [](QWidget *root, const char *role) -> QLabel * {
        for (QLabel *label : root->findChildren<QLabel *>()) {
            if (label->property("role").toString() == QLatin1String(role))
                return label;
        }
        return nullptr;
    };

    auto withIcon = buildPanel("uptime", 136);
    QWidget *withRoot = layoutPanel(*withIcon, 136);
    QLabel *withGlyph = roleLabel(withRoot, "meter-icon");
    QLabel *withValue = roleLabel(withRoot, "value");
    check(withGlyph != nullptr && !withGlyph->isHidden(), "uptime shows its icon by default");
    check(withValue != nullptr && (withValue->alignment() & Qt::AlignRight),
          "uptime value is right-aligned beside the icon");

    auto withoutIcon = buildPanel("uptime", 136, false);
    QWidget *root = layoutPanel(*withoutIcon, 136);
    QLabel *glyph = roleLabel(root, "meter-icon");
    QLabel *value = roleLabel(root, "value");
    check(glyph != nullptr && glyph->isHidden(), "hiding the uptime icon hides the glyph");
    check(value != nullptr && (value->alignment() & Qt::AlignHCenter),
          "uptime value is centred without the icon");
    if (value) {
        const QRect rect(value->mapTo(root, QPoint(0, 0)), value->size());
        check(std::abs(rect.center().x() - root->width() / 2) <= 2,
              "centred uptime sits in the middle of the panel");
    }
}

void testGpuTextOverlay() {
    auto built = buildPanel("gpu", 136, std::nullopt, true);
    QWidget *root = layoutPanel(*built, 136);
    check(built->panel.has_value() && root != nullptr, "gpu panel builds");
    if (!built->panel || !root)
        return;

    const std::vector<xerotop::Graph *> graphs = graphsIn(root);
    check(graphs.size() == 1, "gpu has one history graph");
    QLabel *vram = nullptr;
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->property("role").toString() == QLatin1String("sub")) {
            vram = label;
            break;
        }
    }
    check(graphs.size() == 1 && vram != nullptr, "gpu has a VRAM reading");
    if (graphs.size() != 1 || !vram)
        return;

    xerotop::Graph *graph = graphs.front();
    check(vram->parentWidget() == graph, "the VRAM reading starts over the graph");
    const QRect vramRect = rectIn(vram, graph);
    check(vramRect.left() >= 0 && vramRect.right() <= graph->width(),
          "the overlay reading stays inside the graph");
    check(vramRect.left() <= 4 && vramRect.bottom() == graph->height() - 1,
          "the overlay reading sits at the bottom left of the graph");

    graph->push({42.0});
    const std::size_t samples = graph->sampleCount();
    built->panel->setTextOverlay(false);
    activateLayouts(root);
    check(vram->parentWidget() == root, "turning the option off moves the reading below the graph");
    check(graph->sampleCount() == samples, "moving the reading keeps graph history");

    built->panel->setTextOverlay(true);
    activateLayouts(root);
    check(vram->parentWidget() == graph, "turning the option on moves the reading back over the graph");
    check(graph->sampleCount() == samples, "moving the reading back keeps graph history");
}

void testDiskTextOverlay() {
    auto built = buildPanel("disk", 136, std::nullopt, true, true, false);
    QWidget *root = layoutPanel(*built, 136);
    check(built->panel.has_value() && root != nullptr, "disk panel builds");
    if (!built->panel || !root)
        return;

    const std::vector<xerotop::Graph *> graphs = graphsIn(root);
    check(graphs.size() == 2, "disk has read and write history graphs");
    QLabel *rate = nullptr;
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->property("role").toString() == QLatin1String("sub") &&
            label->text().startsWith(QLatin1String("R:"))) {
            rate = label;
            break;
        }
    }
    check(graphs.size() == 2 && rate != nullptr, "disk has an R/W reading");
    if (graphs.size() != 2 || !rate)
        return;

    xerotop::Graph *write = graphs.back();
    check(rate->parentWidget() == write, "the R/W reading starts over the lower graph");
    const QRect rateRect = rectIn(rate, write);
    check(rateRect.left() >= 0 && rateRect.right() <= write->width(),
          "the disk overlay stays inside the graph");
    check(rateRect.left() <= 4 && rateRect.bottom() == write->height() - 1,
          "the disk overlay sits at the bottom left of the graph");

    write->push({42.0});
    const std::size_t samples = write->sampleCount();
    built->panel->setTextOverlay(false);
    activateLayouts(root);
    check(rate->parentWidget() == root,
          "turning the option off moves the R/W reading below the graph");
    check(write->sampleCount() == samples, "moving the R/W reading keeps graph history");

    built->panel->setTextOverlay(true);
    activateLayouts(root);
    check(rate->parentWidget() == write,
          "turning the option on moves the R/W reading back over the graph");
    check(write->sampleCount() == samples, "moving the R/W reading back keeps graph history");
}

void testOverlayCornerPlacement() {
    auto cpu = buildPanel("cpu", 136, std::nullopt, true);
    QWidget *root = layoutPanel(*cpu, 136);
    check(cpu->panel.has_value() && root != nullptr, "cpu overlay panel builds");
    if (!cpu->panel || !root)
        return;

    const std::vector<xerotop::Graph *> graphs = graphsIn(root);
    check(graphs.size() == 1, "cpu has one history graph");
    if (graphs.size() != 1)
        return;
    xerotop::Graph *graph = graphs.front();
    QLabel *value = nullptr;
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->property("role").toString() == QLatin1String("value") &&
            label->parentWidget() == graph) {
            value = label;
            break;
        }
    }
    check(value != nullptr, "cpu reading starts over the graph");
    if (!value)
        return;

    graph->push({25.0});
    const std::size_t samples = graph->sampleCount();
    const Qt::Alignment originalAlignment = value->alignment();
    const QRect autoRect = rectIn(value, graph);
    check(autoRect.left() == 4 && autoRect.right() >= graph->width() - 6 &&
              autoRect.bottom() == graph->height() - 1,
          "auto keeps the full-width bottom row");

    check(cpu->panel->setTextOverlayCorner != nullptr, "cpu has a live overlay-corner setter");
    cpu->panel->setTextOverlayCorner(xerotop::OverlayTextCorner::TopLeft);
    const QRect topLeft = rectIn(value, graph);
    check(topLeft.left() == 4 && topLeft.top() == 0 &&
              topLeft.width() < static_cast<int>(graph->width()) - 8,
          "explicit top-left places a compact reading at the chart's top left");

    cpu->panel->setTextOverlayCorner(xerotop::OverlayTextCorner::BottomCenter);
    const QRect bottomCenter = rectIn(value, graph);
    check(std::abs(bottomCenter.center().x() - graph->width() / 2) <= 2 &&
              bottomCenter.bottom() == graph->height() - 1,
          "explicit bottom-centre places the reading at the chart's bottom centre");
    check(graph->sampleCount() == samples, "moving the reading keeps graph history");

    cpu->panel->setTextOverlay(false);
    check(value->alignment() == originalAlignment,
          "detaching the overlay restores the reading's original alignment");

    auto gpu = buildPanel("gpu", 136, std::nullopt, true);
    QWidget *gpuRoot = layoutPanel(*gpu, 136);
    check(gpu->panel.has_value() && gpuRoot != nullptr, "gpu overlay panel builds");
    if (!gpu->panel || !gpuRoot)
        return;
    const std::vector<xerotop::Graph *> gpuGraphs = graphsIn(gpuRoot);
    check(gpuGraphs.size() == 1, "gpu has one history graph");
    if (gpuGraphs.size() != 1)
        return;
    QLabel *vram = nullptr;
    for (QLabel *label : gpuRoot->findChildren<QLabel *>()) {
        if (label->property("role").toString() == QLatin1String("sub") &&
            label->parentWidget() == gpuGraphs.front()) {
            vram = label;
            break;
        }
    }
    check(vram != nullptr, "gpu VRAM reading starts over the graph");
    if (!vram)
        return;
    if (gpu->panel->setTextOverlayCorner) {
        gpu->panel->setTextOverlayCorner(xerotop::OverlayTextCorner::TopRight);
        const QRect topRight = rectIn(vram, gpuGraphs.front());
        check(topRight.right() >= gpuGraphs.front()->width() - 6 && topRight.top() == 0,
              "explicit top-right places the secondary reading at the chart's top right");
    }
}

void testElidedLabel() {
    xerotop::ElidedLabel label;
    label.setProperty("role", "sub");
    label.resize(48, 20);
    const QString full = QStringLiteral("a-very-long-process-name-that-does-not-fit");
    label.setFullText(full);
    check(label.text() != full, "long label is elided");
    check(label.text().endsWith(QChar(0x2026)), "elided label ends with an ellipsis");
    check(label.toolTip() == full, "elided label keeps the full text in its tooltip");
    check(label.minimumSizeHint().width() == 0, "elided label can shrink to zero width");

    label.resize(480, 20);
    label.setFullText(full);
    check(label.text() == full, "widening restores the full label text");
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    testSensors();
    testSensorNameColumn();
    testAllPanelsAt100();
    testUptimeIcon();
    testGpuTextOverlay();
    testDiskTextOverlay();
    testOverlayCornerPlacement();
    testElidedLabel();

    if (failures == 0)
        std::cout << "sensor panel tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
