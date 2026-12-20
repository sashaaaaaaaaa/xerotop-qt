#include "metric_panels.h"

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>

#include <QColor>
#include <QFontMetrics>
#include <QFontMetricsF>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QProcess>
#include <QResizeEvent>
#include <QStyle>
#include <QString>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include "alerts.h"
#include "chart_scale.h"
#include "style.h"
#include "metrics/metrics.h"
#include "metrics/temp_sampler.h"
#include "panel_util.h"
#include "platform/power.h"
#include "sensors.h"
#include "text_format.h"
#include "widgets/meter_widgets.h"

namespace xerotop {
namespace {

constexpr int graphHeight = 24;
constexpr int miniHeight = 14;
constexpr int defaultIconWidth = 24;
constexpr int meterLengthHorizontal = 56;

/// Content width (inside the bar's 6 px margins and the panel's 4 px padding)
/// below which rows switch to their compact metrics. 136 px thickness gives
/// 116 px of content; 100 px gives 80 px.
constexpr int narrowContentWidth = 116;
/// The same threshold in panel-box coordinates (4 px padding on each side).
constexpr int narrowPanelWidth = narrowContentWidth + 8;

int iconWidthFor(const Theme &theme) {
    return theme.metrics.iconWidth > 0 ? theme.metrics.iconWidth : defaultIconWidth;
}

int meterHeight(const Config &config, const Theme &theme) {
    if (config.bar.meterThickness > 0)
        return std::max(2, config.bar.meterThickness);
    const int themed = theme.metrics.meterHeight;
    return std::max(2, themed > 0 ? themed : 7);
}

Graph *createGraph(const PanelConfig &config, const PanelContext &context, int height,
                   GraphScale scale, Rgba color, double minSpan = 0.0,
                   const QString &colorRole = {},
                   GraphDataRole dataRole = GraphDataRole::None) {
    const bool configHeight = config.graphHeight && *config.graphHeight > 0;
    const bool standard = height == graphHeight;
    const int globalHeight = context.config.graphDefaults.graphHeight;
    // Standard charts: panel > global default > theme chart height.
    // Mini charts stay compact; only an explicit per-panel height overrides them.
    const bool themedHeight = standard && !configHeight && globalHeight <= 0;
    const int resolvedHeight =
        configHeight ? *config.graphHeight
                     : (standard && globalHeight > 0 ? globalHeight
                                                     : (themedHeight
                                                            ? std::max(1, context.theme.metrics.chartHeight)
                                                            : height));
    const double window = config.graphWindow && *config.graphWindow > 0.0
                              ? *config.graphWindow : context.config.graphDefaults.graphWindow;
    const double gamma =
        scale == GraphScale::Fixed ? 1.0 : context.config.bar.graphGamma;
    auto *graph = new Graph(resolvedHeight, scale, gamma,
                            {{color, true}}, std::max(0.1, config.interval), context.smooth,
                            minSpan, window, graphBackground(context.theme), themedHeight);
    if (!colorRole.isEmpty())
        graph->setProperty("colorRole", colorRole);
    // Opt-in GKrellM/krellix scaling. With no `graph_scale` and no followed
    // theme profile this resolves to Legacy and the graph keeps `scale`.
    const ChartScale chartScale = resolveChartScale(config, context.config.bar, context.theme);
    if (chartScale.mode != ChartScaleMode::Legacy)
        graph->setChartScale(chartScale, chartKindFor(config.kind));
    graph->setThemeStyle(context.theme);
    graph->setThemeAssets(context.assets);
    if (dataRole != GraphDataRole::None)
        graph->setDataRoles({dataRole});
    if (context.horizontal) {
        const int width =
            config.graphWidth && *config.graphWidth > 0 ? *config.graphWidth : context.config.graphDefaults.graphWidth;
        graph->setFixedWidth(width);
        graph->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
    return graph;
}

void meterFill(BarMeter *meter, bool horizontal) {
    if (horizontal) {
        meter->setFixedWidth(meterLengthHorizontal);
        meter->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    }
}

/// Move a secondary reading in or out of a graph without rebuilding the panel
/// (and without dropping graph history). `refresh` re-applies the current
/// state after a theme/geometry change.
struct TextOverlay {
    std::function<void(bool)> set;
    std::function<void(OverlayTextCorner)> setCorner;
    std::function<void()> refresh;
};

/// Mark a reading while it is drawn over a chart so the theme's chart text
/// colour applies. The label keeps its original role (and font size); only
/// the colour property is dynamic, and an empty theme colour falls back to the
/// historical value/sub colour through the stylesheet.
void setChartTextProperty(QLabel *label, bool on, bool alt) {
    if (!label)
        return;
    label->setProperty("chart-text",
                       on ? (alt ? QStringLiteral("alt") : QStringLiteral("normal")) : QVariant());
    if (QStyle *style = label->style()) {
        style->unpolish(label);
        style->polish(label);
    }
    label->update();
}

TextOverlay makeTextOverlay(QWidget *root, QLayout *layout, Graph *graph, QLabel *label,
                            bool initial, bool alt = false,
                            OverlayTextCorner corner = OverlayTextCorner::Auto) {
    auto state = std::make_shared<bool>(initial);
    auto cornerState = std::make_shared<OverlayTextCorner>(corner);
    TextOverlay overlay;
    overlay.set = [layout, root, graph, label, state, alt](bool on) {
        const bool onGraph = graph && label && label->parentWidget() == graph;
        *state = on && graph && label;
        if (*state) {
            if (!onGraph)
                layout->removeWidget(label);
            graph->setOverlayWidget(label);
        } else if (onGraph) {
            graph->setOverlayWidget(nullptr);
            layout->addWidget(label);
            label->show();
        } else if (label && layout && label->parentWidget() != layout->parentWidget()) {
            layout->addWidget(label);
            label->show();
        }
        setChartTextProperty(label, *state, alt);
        if (layout)
            layout->invalidate();
        root->updateGeometry();
    };
    overlay.setCorner = [graph, cornerState](OverlayTextCorner value) {
        *cornerState = value;
        if (graph)
            graph->setOverlayCorner(value);
    };
    overlay.refresh = [set = overlay.set, setCorner = overlay.setCorner, state, cornerState] {
        setCorner(*cornerState);
        set(*state);
    };
    overlay.setCorner(corner);
    overlay.set(initial);
    return overlay;
}

QString percentText(double value) { return QString::number(std::lround(value)) + QLatin1Char('%'); }

void setFormattedValue(QLabel *label, const PanelConfig &config,
                       const TextFormatValues &values, const QString &fallback) {
    if (!label)
        return;
    if (const auto text = maybeFormatPanelText(config.textFormat, values, config.kind))
        label->setText(QString::fromStdString(*text));
    else
        label->setText(fallback);
}

/// Threshold checks run from the panel's existing reading, so no timer, extra
/// sampler or config read is involved. With no thresholds the state is `None`
/// and neither the label nor the meter is touched.
void setAlertState(QLabel *label, BarMeter *meter, double reading,
                   const PanelConfig &config, const Theme &theme) {
    const AlertLevel level = evaluateAlert(reading, config);
    applyAlertState(label, level);
    applyMeterAlert(meter, level, theme);
}

QColor colorVariant(const Rgba &color) {
    return QColor::fromRgbF(color.r, color.g, color.b, color.a);
}

/// A row that reacts to mouse wheel / buttons (volume, brightness, battery).
///
/// The icon, level bar and value are placed by hand: a QHBoxLayout would keep
/// the full 24 px icon and 4 px spacing at 100 px thickness, squeezing the
/// meter or clipping the value. Narrow rows shrink the icon and gaps instead.
class MeterRow : public QWidget {
public:
    std::function<void(double)> onScroll;
    std::function<void()> onClick;
    std::function<void()> onRightClick;

    void setParts(QLabel *icon, BarMeter *bar, QLabel *value, bool horizontal, int wideIconWidth,
                  int rowSpacing) {
        m_icon = icon;
        m_bar = bar;
        m_value = value;
        m_horizontal = horizontal;
        m_wideIconWidth = std::max(1, wideIconWidth);
        m_rowSpacing = std::max(0, rowSpacing);
        for (QWidget *widget : {static_cast<QWidget *>(icon), static_cast<QWidget *>(bar),
                                static_cast<QWidget *>(value)}) {
            if (widget && widget->parentWidget() != this)
                widget->setParent(this);
        }
        relayout();
    }

    void setMetrics(int wideIconWidth, int rowSpacing) {
        m_wideIconWidth = std::max(1, wideIconWidth);
        m_rowSpacing = std::max(0, rowSpacing);
        relayout();
    }

    void relayout() {
        if (!m_icon || !m_bar || !m_value)
            return;
        m_icon->ensurePolished();
        m_value->ensurePolished();

        const int w = width();
        const bool narrow = !m_horizontal && w > 0 && w < narrowContentWidth + 8;
        const int marginX = narrow ? 2 : 4;
        const int marginY = 1;
        const int spacing = narrow ? std::max(2, m_rowSpacing / 2) : m_rowSpacing;
        const int icon = narrow ? std::min(18, m_wideIconWidth) : m_wideIconWidth;
        const int valueWidth =
            m_value->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 4;
        if (m_value->minimumWidth() != valueWidth)
            m_value->setMinimumWidth(valueWidth);
        const int barHeight = std::max(1, m_bar->minimumHeight());
        const int rowHeight = std::max(
            {m_icon->sizeHint().height(), m_value->sizeHint().height(), barHeight, 1});

        const int hintWidth = 2 * marginX + icon + 2 * spacing + valueWidth +
                              (m_horizontal ? meterLengthHorizontal : 40);
        if (hintWidth != m_hintWidth || rowHeight + 2 * marginY != m_hintHeight) {
            m_hintWidth = hintWidth;
            m_hintHeight = rowHeight + 2 * marginY;
            updateGeometry();
        }

        const int contentWidth = std::max(0, (w > 0 ? w : hintWidth) - 2 * marginX);
        const int barWidth = std::max(0, contentWidth - icon - valueWidth - 2 * spacing);
        const int x = marginX;
        m_icon->setGeometry(x, marginY, icon, rowHeight);
        m_bar->setGeometry(x + icon + spacing, marginY + (rowHeight - barHeight) / 2, barWidth,
                           barHeight);
        m_bar->setVisible(barWidth > 0);
        m_value->setGeometry(x + icon + spacing + barWidth + spacing, marginY, valueWidth,
                             rowHeight);
    }

    QSize sizeHint() const override { return QSize(m_hintWidth, m_hintHeight); }
    QSize minimumSizeHint() const override { return QSize(0, m_hintHeight); }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        relayout();
    }

    void wheelEvent(QWheelEvent *event) override {
        if (!onScroll) {
            QWidget::wheelEvent(event);
            return;
        }
        onScroll(event->angleDelta().y() >= 0 ? 1.0 : -1.0);
        event->accept();
    }

    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && onClick) {
            onClick();
            event->accept();
            return;
        }
        if (event->button() == Qt::RightButton && onRightClick) {
            onRightClick();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }

private:
    QLabel *m_icon = nullptr;
    BarMeter *m_bar = nullptr;
    QLabel *m_value = nullptr;
    bool m_horizontal = false;
    int m_wideIconWidth = defaultIconWidth;
    int m_rowSpacing = 4;
    int m_hintWidth = 60;
    int m_hintHeight = 20;
};

/// Put the theme's optional panel artwork in front of a heading row, after the
/// leading placement spacer so the heading position still controls centring.
void addHeadingIcon(QWidget *row, const PanelConfig &config, const PanelContext &context) {
    auto *layout = qobject_cast<QHBoxLayout *>(row->layout());
    if (!layout || !config.showIcon.value_or(true))
        return;
    layout->insertWidget(headingInsertIndex(row), headingIcon(context, row), 0);
}

std::optional<Panel> buildCpu(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    const QString name = config.core < 0 ? QStringLiteral("CPU")
                                         : QStringLiteral("CPU%1").arg(config.core);
    auto [row, value] = headerRow(name, config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);

    const bool cpuStack = config.cpuStack.value_or(false);
    Graph *graph = nullptr;
    if (config.graph) {
        if (cpuStack) {
            std::vector<GraphSeries> series = {
                {context.theme.palette().amber, true},  // user
                {context.theme.palette().red, true},    // sys
                {context.theme.palette().violet, true}, // nice
            };
            const bool configHeight = config.graphHeight && *config.graphHeight > 0;
            const int globalHeight = context.config.graphDefaults.graphHeight;
            const bool themedHeight = !configHeight && globalHeight <= 0;
            const int resolvedHeight =
                configHeight ? *config.graphHeight
                             : (globalHeight > 0 ? globalHeight
                                                : std::max(1, context.theme.metrics.chartHeight));
            const double window = config.graphWindow && *config.graphWindow > 0.0
                                      ? *config.graphWindow : context.config.graphDefaults.graphWindow;
            graph = new Graph(resolvedHeight, GraphScale::DynamicRange, 1.0, std::move(series),
                              std::max(0.1, config.interval), context.smooth,
                              0.0, window, graphBackground(context.theme), themedHeight);
            // Without this the three fills all start at the baseline, so the
            // last series paints over user/sys and the chart looks single-hued.
            graph->setStacked(true);
            graph->setProperty("colorRole", QStringLiteral("stack_cpu"));
            const ChartScale chartScale = resolveChartScale(config, context.config.bar, context.theme);
            if (chartScale.mode != ChartScaleMode::Legacy)
                graph->setChartScale(chartScale, chartKindFor(config.kind));
            graph->setThemeStyle(context.theme);
            graph->setThemeAssets(context.assets);
            if (context.horizontal) {
                const int width = config.graphWidth && *config.graphWidth > 0 ? *config.graphWidth
                                                                              : context.config.graphDefaults.graphWidth;
                graph->setFixedWidth(width);
                graph->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
            }
        } else {
            graph = createGraph(config, context, graphHeight, GraphScale::DynamicRange,
                                context.theme.palette().green, 0.0, QStringLiteral("green"));
        }
    }
    if (graph)
        layout->addWidget(graph);
    // GKrellM draws the CPU reading on the chart. Keep it in the heading row
    // unless the panel/theme asks for the overlay; either way no rebuild (and
    // therefore no graph history) is involved.
    const TextOverlay overlay = makeTextOverlay(
        root, row->layout(), graph, value, config.overlayText.value_or(false), false,
        config.overlayTextCorner.value_or(OverlayTextCorner::Auto));

    auto *bar = new BarMeter(meterHeight(context.config, context.theme), 100.0,
                             context.theme.palette().green);
    bar->setProperty("colorRole", QStringLiteral("green"));
    bar->setThemeStyle(context.theme);
    bar->setThemeAssets(context.assets);
    bar->setPanelKind(context.panelKind);
    meterFill(bar, context.horizontal);
    layout->addWidget(bar);
    bar->setVisible(config.showBar.value_or(false));

    auto cores = std::make_shared<std::optional<metrics::CpuCores>>();
    auto times = std::make_shared<std::optional<metrics::CpuTimes>>();
    if (cpuStack)
        times->emplace(config.core);
    else
        cores->emplace();
    const int target = config.core;
    const auto busyFor = [target](const std::vector<double> &samples) {
        if (target < 0) {
            const double count = static_cast<double>(std::max<std::size_t>(1, samples.size()));
            double busy = 0.0;
            for (double sample : samples)
                busy += sample;
            return busy / count;
        }
        return static_cast<std::size_t>(target) < samples.size()
                   ? samples[static_cast<std::size_t>(target)]
                   : 0.0;
    };

    Panel panel;
    panel.widget = root;
    auto live = std::make_shared<PanelConfig>(config);
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.setBarVisible = [bar](bool on) { if (bar) bar->setVisible(on); };
    panel.setTextOverlay = overlay.set;
    panel.setTextOverlayCorner = overlay.setCorner;
    panel.relayout = overlay.refresh;
    value->setText(percentText(0.0));

    // Optional GKrellM-style split cadence: the bar samples the CPU at
    // `bar_interval` with an EMA-smoothed krell, while the reading and chart
    // keep the panel's normal `interval`. A separate sampler keeps the windows
    // independent, just as gkrellm reads every tick but stores chart data once
    // a second. Nothing is created (or waking) unless the option is set.
    struct BarCadence {
        double interval = 0.0;
        int emaPeriod = 3;
    };
    auto cadence = std::make_shared<BarCadence>();
    auto fastCores = std::make_shared<std::optional<metrics::CpuCores>>();
    auto fastTimes = std::make_shared<std::optional<metrics::CpuTimes>>();
    if (cpuStack)
        fastTimes->emplace(config.core);
    auto smoother = std::make_shared<metrics::KrellSmoother>(3);
    auto *barTimer = new QTimer(root);
    barTimer->setTimerType(Qt::CoarseTimer);
    const double powerMultiplier =
        std::max(1.0, context.config.power.batteryIntervalMultiplier);

    int ticksToPowerCheck = 0;
    const auto fastTick = [=]() mutable {
        // Slow the fast bar on battery just like every other panel interval.
        // Checking power state once a second keeps the 10 Hz path out of /sys.
        if (--ticksToPowerCheck <= 0) {
            ticksToPowerCheck = std::max(1, static_cast<int>(std::ceil(1.0 / cadence->interval)));
            const double seconds = cadence->interval * (onBattery() ? powerMultiplier : 1.0);
            const int ms = std::max(50, static_cast<int>(std::ceil(seconds * 1000.0)));
            if (barTimer->interval() != ms)
                barTimer->setInterval(ms);
        }

        double busy = 0.0;
        if (cpuStack) {
            if (!*fastTimes)
                fastTimes->emplace(target);
            const auto bd = (*fastTimes)->sample();
            busy = bd.user + bd.sys + ((live->omitNice.value_or(false)) ? 0.0 : bd.nice);
        } else {
            if (!*fastCores)
                fastCores->emplace();
            busy = busyFor((*fastCores)->sample());
        }
        // gkrellm updates the krell every tick but draws the numeric reading
        // from stored chart data on the second tick, so leave `value` alone.
        if (bar)
            bar->setValue(smoother->update(busy));
    };
    QObject::connect(barTimer, &QTimer::timeout, root, fastTick);

    const auto refreshCadence = [=](const PanelConfig &pc) {
        const double requested = pc.barInterval.value_or(0.0);
        cadence->interval = requested > 0.0 ? std::max(0.05, requested) : 0.0;
        cadence->emaPeriod = pc.barEmaPeriod.value_or(3);
        smoother->setPeriod(cadence->emaPeriod);
        if (cadence->interval <= 0.0) {
            barTimer->stop();
            fastCores->reset(); // don't carry a stale delta across a long pause
            if (*fastTimes)
                fastTimes->emplace(target);
            smoother->reset();
            return;
        }
        if (!barTimer->isActive()) {
            fastCores->reset();
            if (*fastTimes)
                fastTimes->emplace(target);
            smoother->reset();
        }
        const double seconds = cadence->interval * (onBattery() ? powerMultiplier : 1.0);
        barTimer->setInterval(std::max(50, static_cast<int>(std::ceil(seconds * 1000.0))));
        if (!barTimer->isActive())
            barTimer->start();
    };
    panel.refreshBarCadence = refreshCadence;
    refreshCadence(config);

    panel.update = [cores, times, value, graph, bar, target, cadence, busyFor, live, cpuStack,
                    theme = &context.theme] {
        TextFormatValues fmt;
        fmt.label = live->core < 0 ? "CPU" : ("CPU" + std::to_string(live->core));
        metrics::CpuBreakdown bd;
        double busy = 0.0;
        if (cpuStack) {
            if (!*times)
                times->emplace(target);
            bd = (*times)->sample();
            fmt.userPercent = bd.user;
            fmt.sysPercent = bd.sys;
            fmt.nicePercent = bd.nice;
            busy = bd.user + bd.sys + ((live->omitNice.value_or(false)) ? 0.0 : bd.nice);
        } else {
            if (!*cores)
                cores->emplace();
            busy = busyFor((*cores)->sample());
        }
        fmt.percent = busy;
        setFormattedValue(value, *live, fmt, percentText(busy));
        setAlertState(value, bar, busy, *live, *theme);
        // In fast mode the bar is owned by the fast timer; only the default
        // shared-cadence path drives it from this sample.
        if (bar && cadence->interval <= 0.0)
            bar->setValue(busy);
        if (graph) {
            if (cpuStack) {
                // GKrellM omit_nice affects the krell/reading total; chart hide is
                // a separate config flag we don't have, so keep the nice series.
                graph->push({bd.user, bd.sys, bd.nice});
            } else {
                graph->push({busy});
            }
        }
    };
    if (graph)
        panel.setSmooth = [graph](bool on) { graph->setSmooth(on); };
    return panel;
}

std::optional<Panel> buildMemory(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    auto [row, value] = headerRow(QStringLiteral("MEM"), config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);

    Graph *graph = config.graph
                       ? createGraph(config, context, graphHeight, GraphScale::DynamicRange,
                                     context.theme.palette().violet, 0.0, QStringLiteral("violet"))
                       : nullptr;
    if (graph)
        layout->addWidget(graph);
    const TextOverlay overlay = makeTextOverlay(
        root, row->layout(), graph, value, config.overlayText.value_or(false), false,
        config.overlayTextCorner.value_or(OverlayTextCorner::Auto));

    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> {
        return std::max(0.1, pc.interval);
    };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.setTextOverlay = overlay.set;
    panel.setTextOverlayCorner = overlay.setCorner;
    panel.relayout = overlay.refresh;
    panel.update = [value, graph, live, theme = &context.theme] {
        const double used = metrics::memoryDetail().usedPercent;
        value->setText(percentText(used));
        setAlertState(value, nullptr, used, *live, *theme);
        if (graph)
            graph->push({used});
    };
    if (graph)
        panel.setSmooth = [graph](bool on) { graph->setSmooth(on); };
    return panel;
}

std::optional<Panel> buildGpu(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    auto [row, value] = headerRow(QStringLiteral("GPU"), config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);

    Graph *graph = config.graph
                       ? createGraph(config, context, graphHeight, GraphScale::DynamicRange,
                                     context.theme.palette().red, 0.0, QStringLiteral("red"))
                       : nullptr;
    if (graph)
        layout->addWidget(graph);

    QLabel *vram = subLabel();
    // Keep the VRAM reading below the graph by default, or draw it over the
    // chart when the panel asks for it. The live callback moves the same label,
    // so toggling the option keeps the graph history.
    const TextOverlay overlay = makeTextOverlay(
        root, layout, graph, vram, config.overlayText.value_or(false), true,
        config.overlayTextCorner.value_or(OverlayTextCorner::Auto));

    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> {
        return std::max(0.1, pc.interval);
    };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.setTextOverlay = overlay.set;
    panel.setTextOverlayCorner = overlay.setCorner;
    panel.relayout = overlay.refresh;
    panel.update = [value, vram, graph, live, theme = &context.theme] {
        if (const auto status = metrics::gpu()) {
            value->setText(percentText(status->busyPercent));
            setAlertState(value, nullptr, status->busyPercent, *live, *theme);
            vram->setText(QStringLiteral("%1G/%2G")
                              .arg(status->usedGb, 0, 'f', 1)
                              .arg(status->totalGb, 0, 'f', 1));
            if (graph)
                graph->push({status->busyPercent});
        } else {
            value->setText(QStringLiteral("--"));
            applyAlertState(value, AlertLevel::None);
        }
    };
    if (graph)
        panel.setSmooth = [graph](bool on) { graph->setSmooth(on); };
    return panel;
}

std::optional<Panel> buildDisk(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    auto [row, value] = headerRow(QStringLiteral("DISK"), config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);
    if (!config.showCapacity)
        value->setText(QString());

    BarMeter *capacityBar = nullptr;
    QLabel *capacityLabel = nullptr;
    if (config.showCapacity) {
        auto *usageRow = new QWidget;
        auto *usageLayout = new QHBoxLayout(usageRow);
        usageLayout->setContentsMargins(0, 0, 0, 0);
        usageLayout->setSpacing(6);
        capacityBar = new BarMeter(meterHeight(context.config, context.theme), 100.0,
                                   context.theme.palette().cyan);
        capacityBar->setProperty("colorRole", QStringLiteral("cyan"));
        capacityBar->setProperty("alertBaseColor", colorVariant(context.theme.palette().cyan));
        capacityBar->setThemeStyle(context.theme);
        capacityBar->setThemeAssets(context.assets);
        capacityBar->setPanelKind(context.panelKind);
        meterFill(capacityBar, context.horizontal);
        capacityLabel = subLabel();
        capacityLabel->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        usageLayout->addWidget(capacityBar, 1);
        usageLayout->addWidget(capacityLabel, 0);
        layout->addWidget(usageRow);
    }

    const Rgba cyan = context.theme.palette().cyan;
    const Rgba amber = context.theme.palette().amber;
    Graph *read = config.graph ? createGraph(config, context, miniHeight, GraphScale::DynamicRange,
                                             cyan, 0.0, QStringLiteral("cyan"),
                                             GraphDataRole::In)
                               : nullptr;
    if (read)
        layout->addWidget(read);
    Graph *write = config.graph ? createGraph(config, context, miniHeight, GraphScale::DynamicRange,
                                              amber, 0.0, QStringLiteral("amber"),
                                              GraphDataRole::Out)
                                : nullptr;
    if (write)
        layout->addWidget(write);

    QLabel *totalRow = nullptr;
    if (config.showDiskTotal) {
        totalRow = subLabel();
        layout->addWidget(totalRow);
    }
    // The R/W row sits below both charts, so overlay it on the lower (write)
    // graph: its bottom-left is also the bottom-left of the disk charts.
    Graph *overlayGraph = write ? write : read;
    const TextOverlay overlay =
        makeTextOverlay(root, layout, overlayGraph, totalRow, config.overlayText.value_or(false),
                        true, config.overlayTextCorner.value_or(OverlayTextCorner::Auto));

    auto disk = std::make_shared<metrics::Disk>();
    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.setTextOverlay = overlay.set;
    panel.setTextOverlayCorner = overlay.setCorner;
    panel.relayout = overlay.refresh;
    panel.update = [value, capacityBar, capacityLabel, totalRow, read, write, disk, live,
                    theme = &context.theme] {
        if (capacityBar) {
            if (const auto usage = metrics::diskUsage()) {
                TextFormatValues fmt;
                fmt.label = "DISK";
                fmt.percent = usage->percent;
                fmt.usedGb = usage->usedGb;
                fmt.totalGb = usage->totalGb;
                setFormattedValue(value, *live, fmt, percentText(usage->percent));
                setAlertState(value, capacityBar, usage->percent, *live, *theme);
                capacityLabel->setText(QStringLiteral("%1G/%2G")
                                           .arg(usage->usedGb, 0, 'f', 0)
                                           .arg(usage->totalGb, 0, 'f', 0));
                capacityBar->setValue(usage->percent);
            }
        }
        const auto [r, w] = disk->sample();
        if (totalRow) {
            TextFormatValues fmt;
            fmt.label = "DISK";
            fmt.readBytesPerSec = r;
            fmt.writeBytesPerSec = w;
            if (const auto text = maybeFormatPanelText(live->textFormat, fmt, "disk"))
                totalRow->setText(QString::fromStdString(*text));
            else
                totalRow->setText(QStringLiteral("R:%1 W:%2")
                                      .arg(QString::fromStdString(metrics::formatRate(r)),
                                           QString::fromStdString(metrics::formatRate(w))));
        }
        if (read)
            read->push({r});
        if (write)
            write->push({w});
    };
    if (read || write) {
        panel.setSmooth = [read, write](bool on) {
            if (read)
                read->setSmooth(on);
            if (write)
                write->setSmooth(on);
        };
    }
    return panel;
}

std::optional<Panel> buildNet(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    auto [row, value] = headerRow(QStringLiteral("NET"), config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);

    // The widgets stay in the panel even for palettes without artwork, so a
    // later theme switch can reveal them through restyle() without rebuilding
    // the panel and losing graph history.
    auto *rxLed = new NetLedIndicator(false, root);
    auto *txLed = new NetLedIndicator(true, root);
    rxLed->setTheme(context.theme, context.assets);
    txLed->setTheme(context.theme, context.assets);
    const NetLedMode ledMode = config.netLeds.value_or(NetLedMode::Auto);
    rxLed->setMode(ledMode);
    txLed->setMode(ledMode);

    const Rgba cyan = context.theme.palette().cyan;
    const Rgba amber = context.theme.palette().amber;
    Graph *down = config.graph ? createGraph(config, context, miniHeight, GraphScale::DynamicRange,
                                             cyan, 0.0, QStringLiteral("cyan"),
                                             GraphDataRole::In)
                               : nullptr;
    if (down)
        layout->addWidget(down);
    Graph *up = config.graph ? createGraph(config, context, miniHeight, GraphScale::DynamicRange,
                                           amber, 0.0, QStringLiteral("amber"),
                                           GraphDataRole::Out)
                             : nullptr;
    if (up)
        layout->addWidget(up);
    const TextOverlay overlay =
        makeTextOverlay(root, row->layout(), up ? up : down, value,
                        config.overlayText.value_or(false), false,
                        config.overlayTextCorner.value_or(OverlayTextCorner::Auto));

    // The two rates can fill a narrow row on their own. Judge the icon against
    // the widest usual reading so that it does not come and go with traffic.
    const auto fitIcon = [row = row, value = value] {
        auto *icon = row->findChild<PanelIconLabel *>();
        if (!icon)
            return;
        value->ensurePolished();
        const int needed =
            icon->width() + row->layout()->spacing() +
            value->fontMetrics().horizontalAdvance(QStringLiteral("\u21939999 \u21919999"));
        icon->setHidden(!icon->hasArtwork() || needed > row->width());
    };

    auto net = std::make_shared<metrics::Net>();
    const bool human = config.humanReadable.value_or(true);
    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.setTextOverlay = overlay.set;
    panel.setTextOverlayCorner = overlay.setCorner;
    panel.setNetLedMode = [rxLed, txLed](NetLedMode mode) {
        rxLed->setMode(mode);
        txLed->setMode(mode);
    };
    panel.update = [value, down, up, net, human, fitIcon, rxLed, txLed, live,
                    theme = &context.theme] {
        fitIcon();
        const auto [rx, tx] = net->sample();
        rxLed->setActive(rx > 0.0);
        txLed->setActive(tx > 0.0);
        TextFormatValues fmt;
        fmt.label = "NET";
        fmt.rxBytesPerSec = rx;
        fmt.txBytesPerSec = tx;
        const QString fallback = QStringLiteral("\u2193%1 \u2191%2")
                                     .arg(QString::fromStdString(metrics::formatKbps(rx, human)),
                                          QString::fromStdString(metrics::formatKbps(tx, human)));
        setFormattedValue(value, *live, fmt, fallback);
        // GKrellM's net alert sees rx+tx in bytes/s; xerotop's rate sampler
        // already produces the same unit, so the threshold applies directly.
        setAlertState(value, nullptr, rx + tx, *live, *theme);
        if (down)
            down->push({rx});
        if (up)
            up->push({tx});
    };
    panel.relayout = [fitIcon, refresh = overlay.refresh] {
        fitIcon();
        refresh();
    };
    if (down || up) {
        panel.setSmooth = [down, up](bool on) {
            if (down)
                down->setSmooth(on);
            if (up)
                up->setSmooth(on);
        };
    }
    return panel;
}

std::optional<Panel> buildUptime(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());

    auto *row = new QWidget;
    // Text-only meter rows own the optional text_meter_bg background; the QSS
    // role lets a theme restyle it live.
    row->setProperty("role", "text-meter");
    row->setAttribute(Qt::WA_StyledBackground, true);
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(context.theme.metrics.rowSpacing);

    auto *icon = panelIcon(QStringLiteral("\uF250"), "meter-icon", context);
    icon->setFixedWidth(iconWidthFor(context.theme));
    icon->setAlignment(Qt::AlignCenter);
    const bool showIcon = config.showIcon.value_or(true);
    auto *value = panelLabel(QStringLiteral("--"), "value");
    value->setAlignment(showIcon ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignCenter);
    value->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    rowLayout->addWidget(icon);
    rowLayout->addWidget(value, 1);
    // Without the icon the reading is the whole panel, so centre it instead
    // of leaving it pressed against the right edge.
    if (!showIcon)
        icon->setVisible(false);
    layout->addWidget(row);

    QLabel *load = nullptr;
    if (config.showLoad) {
        load = subLabel();
        load->setAlignment(showIcon ? Qt::AlignRight | Qt::AlignVCenter : Qt::AlignCenter);
        layout->addWidget(load);
    }

    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> {
        return std::max(0.1, pc.interval);
    };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.update = [value, load, live] {
        const auto seconds = metrics::uptimeSeconds();
        const auto average = metrics::loadAverage();
        TextFormatValues fmt;
        fmt.label = "UP";
        if (seconds)
            fmt.uptimeSeconds = static_cast<std::uint64_t>(*seconds);
        if (average) {
            fmt.load1 = average->one;
            fmt.load5 = average->five;
            fmt.load15 = average->fifteen;
        }
        QString fallback = QStringLiteral("--");
        if (seconds) {
            const auto total = static_cast<unsigned long long>(*seconds);
            const unsigned long long days = total / 86400;
            const unsigned long long hours = (total % 86400) / 3600;
            const unsigned long long minutes = (total % 3600) / 60;
            if (days > 0)
                fallback = QStringLiteral("%1d %2h").arg(days).arg(hours);
            else if (hours > 0)
                fallback = QStringLiteral("%1h %2m").arg(hours).arg(minutes);
            else
                fallback = QStringLiteral("%1m").arg(minutes);
        }
        setFormattedValue(value, *live, fmt, fallback);
        if (load) {
            if (average)
                load->setText(QStringLiteral("%1 %2 %3")
                                  .arg(average->one, 0, 'f', 2)
                                  .arg(average->five, 0, 'f', 2)
                                  .arg(average->fifteen, 0, 'f', 2));
            else
                load->setText(QString());
        }
    };
    panel.relayout = [icon, row, theme = &context.theme] {
        icon->setFixedWidth(iconWidthFor(*theme));
        if (auto *layout = qobject_cast<QHBoxLayout *>(row->layout()))
            layout->setSpacing(theme->metrics.rowSpacing);
    };
    return panel;
}

std::optional<Panel> buildKeyboard(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());

    auto *row = new QWidget;
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(2);

    auto *icon = panelIcon(QStringLiteral("\uF11C"), "meter-icon", context);
    icon->setFixedWidth(iconWidthFor(context.theme));
    icon->setAlignment(Qt::AlignCenter);
    rowLayout->addWidget(icon);
    rowLayout->addStretch(1);

    const QString ledOn = QString::fromStdString(normalizeHex(context.theme.ledOn));
    const QString ledBorder = QString::fromStdString(lightenHex(context.theme.ledOn, 0.25));
    const QString muted = QString::fromStdString(normalizeHex(context.theme.muted));
    const int small = std::clamp(context.theme.fontSmall, 4, 96);
    const auto ledStyles = [&](int padding) {
        const QString on = QStringLiteral("font-size:%1px;font-weight:bold;padding:0 %2px;"
                                          "border-radius:2px;border:1px solid %3;"
                                          "background-color:%4;color:#06140a;")
                               .arg(small)
                               .arg(padding)
                               .arg(ledBorder, ledOn);
        const QString off =
            QStringLiteral("font-size:%1px;font-weight:bold;padding:0 %2px;"
                           "border-radius:2px;border:1px solid rgba(255,255,255,0.15);"
                           "background-color:rgba(255,255,255,0.04);color:%3;")
                .arg(small)
                .arg(padding)
                .arg(muted);
        return std::pair<QString, QString>{on, off};
    };
    const auto [onStyle, offStyle] = ledStyles(2);
    const auto [onCompact, offCompact] = ledStyles(1);

    std::vector<QLabel *> leds;
    auto states = std::make_shared<std::vector<bool>>();
    auto compact = std::make_shared<bool>(false);
    for (const metrics::KeyboardLed &led : metrics::keyboardLeds()) {
        auto *label = new QLabel(QString::fromStdString(led.label));
        label->setAlignment(Qt::AlignCenter);
        label->setTextFormat(Qt::PlainText);
        label->setStyleSheet(led.on ? onStyle : offStyle);
        rowLayout->addWidget(label);
        leds.push_back(label);
        states->push_back(led.on);
    }
    layout->addWidget(row);

    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.update = [leds, states, compact, onStyle, offStyle, onCompact, offCompact] {
        const std::vector<metrics::KeyboardLed> current = metrics::keyboardLeds();
        for (std::size_t i = 0; i < leds.size() && i < current.size(); ++i) {
            (*states)[i] = current[i].on;
            leds[i]->setStyleSheet(current[i].on ? (*compact ? onCompact : onStyle)
                                                : (*compact ? offCompact : offStyle));
        }
    };
    panel.relayout = [root, horizontal = context.horizontal, icon, leds, states, compact, onStyle,
                      offStyle, onCompact, offCompact, theme = &context.theme] {
        const bool narrow =
            !horizontal && root->width() > 0 && root->width() < narrowPanelWidth;
        *compact = narrow;
        // At 100 px there is no room for the glyph plus three LED chips; drop
        // the glyph and tighten the chip padding. The LEDs are the useful part.
        icon->setFixedWidth(iconWidthFor(*theme));
        icon->setVisible(!narrow);
        if (auto *rowLayout = qobject_cast<QHBoxLayout *>(icon->parentWidget()->layout()))
            rowLayout->setSpacing(narrow ? 2 : theme->metrics.rowSpacing);
        for (std::size_t i = 0; i < leds.size(); ++i)
            leds[i]->setStyleSheet((*states)[i] ? (narrow ? onCompact : onStyle)
                                                : (narrow ? offCompact : offStyle));
    };
    return panel;
}

std::optional<Panel> buildCores(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
    auto [row, value] = headerRow(QStringLiteral("CPU"), config.showLabel, context.theme.metrics.panelSpacing, &context.theme);
    addHeadingIcon(row, config, context);
    layout->addWidget(row);

    auto *cores = new CoresMeter(std::max(1, context.theme.metrics.chartHeight),
                                 context.theme.palette().green);
    cores->setProperty("colorRole", QStringLiteral("green"));
    cores->setThemeStyle(context.theme);
    cores->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    layout->addWidget(cores);

    auto sampler = std::make_shared<metrics::CpuCores>();
    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.update = [sampler, value, cores, live, theme = &context.theme] {
        std::vector<double> samples = sampler->sample();
        double average = 0.0;
        if (!samples.empty()) {
            for (double sample : samples)
                average += sample;
            average /= static_cast<double>(samples.size());
        }
        TextFormatValues fmt;
        fmt.label = "CPU";
        fmt.percent = average;
        setFormattedValue(value, *live, fmt, percentText(average));
        setAlertState(value, nullptr, average, *live, *theme);
        cores->setValues(std::move(samples));
    };
    return panel;
}

std::optional<Panel> buildTop(const PanelConfig &config, const PanelContext &context) {
    const std::size_t count =
        std::clamp<std::size_t>(config.count.value_or(5), 1, 20);
    const int columns = std::max(1, config.columns.value_or(1));

    auto *root = context.horizontal ? new QWidget : panelBox(context);
    QBoxLayout *rootLayout = nullptr;
    if (context.horizontal) {
        auto *layout = new QHBoxLayout(root);
        layout->setContentsMargins(4, 0, 4, 0);
        layout->setSpacing(6);
        rootLayout = layout;
        if (config.showLabel) {
            auto *title = panelLabel(QStringLiteral("TOP"), "label");
            title->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            layout->addWidget(titleRow(title, context, config.showIcon.value_or(true)));
        }
    } else {
        auto *layout = qobject_cast<QVBoxLayout *>(root->layout());
        rootLayout = layout;
        if (config.showLabel) {
            auto *title = panelLabel(QStringLiteral("TOP"), "label");
            layout->addWidget(titleRow(title, context, config.showIcon.value_or(true)));
        }
    }

    auto *container = new QWidget;
    auto *containerLayout = new QBoxLayout(context.horizontal ? QBoxLayout::LeftToRight
                                                              : QBoxLayout::TopToBottom,
                                           container);
    containerLayout->setContentsMargins(0, 0, 0, 0);
    containerLayout->setSpacing(context.horizontal ? 10 : 0);
    rootLayout->addWidget(container);

    std::vector<std::pair<ElidedLabel *, QLabel *>> rows;
    const std::size_t perColumn =
        context.horizontal ? static_cast<std::size_t>(columns) : count;
    QVBoxLayout *column = nullptr;
    for (std::size_t i = 0; i < count; ++i) {
        if (i % perColumn == 0) {
            auto *columnWidget = new QWidget;
            column = new QVBoxLayout(columnWidget);
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(2);
            containerLayout->addWidget(columnWidget);
        }
        auto *row = new QWidget;
        auto *rowLayout = new QHBoxLayout(row);
        rowLayout->setContentsMargins(0, 0, 0, 0);
        rowLayout->setSpacing(4);
        auto *name = new ElidedLabel;
        name->setProperty("role", "sub");
        name->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        if (context.horizontal) {
            name->setMaximumWidth(
                name->fontMetrics().horizontalAdvance(QStringLiteral("MMMMMMMMMMMM")));
        } else {
            name->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        }
        auto *value = panelLabel(QString(), "value");
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        rowLayout->addWidget(name, context.horizontal ? 0 : 1);
        rowLayout->addWidget(value, 0);
        if (column)
            column->addWidget(row);
        rows.emplace_back(name, value);
    }

    auto sampler = std::make_shared<metrics::Top>();
    Panel panel;
    panel.widget = root;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.update = [sampler, rows, count] {
        const auto list = sampler->sample(count);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            if (i < list.size()) {
                rows[i].first->setFullText(QString::fromStdString(list[i].first));
                rows[i].second->setText(QString::number(list[i].second, 'f', 1));
            } else {
                rows[i].first->setFullText(QString());
                rows[i].second->setText(QString());
            }
        }
    };
    return panel;
}

struct MeterRowParts {
    MeterRow *row = nullptr;
    QLabel *icon = nullptr;
    BarMeter *bar = nullptr;
    QLabel *value = nullptr;
};

MeterRowParts makeMeterRow(const PanelContext &context, const Rgba &color,
                          const QString &colorRole = {}) {
    MeterRowParts parts;
    parts.row = new MeterRow;
    parts.row->setProperty("role", "panel");
    parts.row->setProperty("interactive", true);

    parts.icon = panelIcon(QString(), "meter-icon", context);
    parts.icon->setAlignment(Qt::AlignCenter);
    parts.icon->setTextFormat(Qt::RichText);
    parts.bar = new BarMeter(meterHeight(context.config, context.theme), 100.0, color);
    if (!colorRole.isEmpty())
        parts.bar->setProperty("colorRole", colorRole);
    // An alert recolours the fill; clearing it returns to this explicit base
    // (theme roles are resolved by applyMeterAlert instead).
    parts.bar->setProperty("alertBaseColor", colorVariant(color));
    parts.bar->setThemeStyle(context.theme);
    parts.bar->setThemeAssets(context.assets);
    parts.bar->setPanelKind(context.panelKind);
    parts.value = panelLabel(QStringLiteral("--"), "value");
    parts.value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    parts.value->setMinimumWidth(
        parts.value->fontMetrics().horizontalAdvance(QStringLiteral("100%")) + 4);

    parts.row->setParts(parts.icon, parts.bar, parts.value, context.horizontal,
                        iconWidthFor(context.theme), context.theme.metrics.rowSpacing);
    return parts;
}

std::optional<Panel> buildBattery(const PanelConfig &config, const PanelContext &context) {
    MeterRowParts parts = makeMeterRow(context, context.theme.palette().red, QStringLiteral("red"));
    auto live = std::make_shared<PanelConfig>(config);
    Panel panel;
    panel.widget = parts.row;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.update = [icon = parts.icon, bar = parts.bar, value = parts.value, live,
                    theme = &context.theme] {
        if (const auto status = metrics::battery()) {
            const double percent = status->percent;
            QString glyph = QStringLiteral("\uF244");
            if (status->status == "Charging")
                glyph = QStringLiteral("\uF0E7");
            else if (percent >= 90.0)
                glyph = QStringLiteral("\uF240");
            else if (percent >= 70.0)
                glyph = QStringLiteral("\uF241");
            else if (percent >= 40.0)
                glyph = QStringLiteral("\uF242");
            else if (percent >= 15.0)
                glyph = QStringLiteral("\uF243");
            icon->setText(glyph);
            TextFormatValues fmt; fmt.label = "BAT"; fmt.percent = percent;
            setFormattedValue(value, *live, fmt, percentText(percent));
            setAlertState(value, bar, percent, *live, *theme);
            bar->setValue(percent);
        } else {
            icon->setText(QStringLiteral("\uF1E6"));
            value->setText(QStringLiteral("AC"));
            applyAlertState(value, AlertLevel::None);
            applyMeterAlert(bar, AlertLevel::None, *theme);
            bar->setValue(100.0);
        }
    };
    panel.relayout = [row = parts.row, theme = &context.theme] {
        row->setMetrics(iconWidthFor(*theme), theme->metrics.rowSpacing);
    };
    return panel;
}

std::optional<Panel> buildVolume(const PanelConfig &config, const PanelContext &context) {
    MeterRowParts parts = makeMeterRow(context, context.theme.palette().green, QStringLiteral("green"));
    const double step = std::max(0.5, config.scrollStep.value_or(2.0));
    const QString mixer = QString::fromStdString(context.config.actions.mixer);

    auto live = std::make_shared<PanelConfig>(config);
    const auto refresh = [icon = parts.icon, bar = parts.bar, value = parts.value, live,
                          theme = &context.theme] {
        if (const auto status = metrics::volume()) {
            QString glyph = QStringLiteral("\uF028");
            if (status->muted || status->percent <= 0.0)
                glyph = QStringLiteral("\uF026");
            else if (status->percent < 50.0)
                glyph = QStringLiteral("\uF027");
            if (status->muted)
                icon->setText(QStringLiteral("<span style=\"color:#ff6666;\">%1</span>").arg(glyph));
            else
                icon->setText(glyph);
            TextFormatValues fmt;
            fmt.label = "VOL";
            fmt.percent = status->percent;
            const QString fallback = status->muted ? QStringLiteral("M") : percentText(status->percent);
            setFormattedValue(value, *live, fmt, fallback);
            setAlertState(value, bar, status->percent, *live, *theme);
            bar->setValue(status->percent);
        } else {
            icon->setText(QStringLiteral("\uF028"));
            value->setText(QStringLiteral("--"));
            applyAlertState(value, AlertLevel::None);
            applyMeterAlert(bar, AlertLevel::None, *theme);
            bar->setValue(0.0);
        }
    };

    parts.row->onScroll = [step, refresh](double direction) {
        metrics::addVolume(direction * step);
        refresh();
    };
    parts.row->onClick = [refresh] {
        metrics::toggleMute();
        refresh();
    };
    parts.row->onRightClick = [mixer] {
        if (!mixer.isEmpty())
            QProcess::startDetached(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), mixer});
    };

    Panel panel;
    panel.widget = parts.row;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.update = [refresh] { refresh(); };
    panel.relayout = [row = parts.row, theme = &context.theme] {
        row->setMetrics(iconWidthFor(*theme), theme->metrics.rowSpacing);
    };
    return panel;
}

std::optional<Panel> buildBrightness(const PanelConfig &config, const PanelContext &context) {
    MeterRowParts parts = makeMeterRow(context, context.theme.palette().amber, QStringLiteral("amber"));
    const double step = std::max(0.5, config.scrollStep.value_or(5.0));

    auto live = std::make_shared<PanelConfig>(config);
    const auto refresh = [icon = parts.icon, bar = parts.bar, value = parts.value, live,
                          theme = &context.theme] {
        icon->setText(QStringLiteral("\uF185"));
        if (const auto percent = metrics::brightnessPercent()) {
            TextFormatValues fmt; fmt.label = "BRI"; fmt.percent = *percent;
            setFormattedValue(value, *live, fmt, percentText(*percent));
            setAlertState(value, bar, *percent, *live, *theme);
            bar->setValue(*percent);
        } else {
            value->setText(QStringLiteral("--"));
            applyAlertState(value, AlertLevel::None);
            applyMeterAlert(bar, AlertLevel::None, *theme);
            bar->setValue(0.0);
        }
    };

    parts.row->onScroll = [step, refresh](double direction) {
        metrics::addBrightness(direction * step);
        refresh();
    };

    Panel panel;
    panel.widget = parts.row;
    panel.interval = std::max(0.1, config.interval);
    panel.refreshInterval = [](const PanelConfig &pc) -> std::optional<double> { return std::max(0.1, pc.interval); };
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.update = [refresh] { refresh(); };
    panel.relayout = [row = parts.row, theme = &context.theme] {
        row->setMetrics(iconWidthFor(*theme), theme->metrics.rowSpacing);
    };
    return panel;
}

// ---- sensors --------------------------------------------------------------

constexpr double fanMaxRpm = 3000.0;

enum class SensorRowKind { Temp, Fan, Voltage, Avg };

class SensorRowWidget;

struct SensorRow {
    SensorRowWidget *row = nullptr;
    BarMeter *bar = nullptr;
    Graph *graph = nullptr;
    QLabel *value = nullptr;
    int index = -1; // snapshot slot; -1 for the computed average row
    SensorRowKind kind = SensorRowKind::Temp;
};

/// One sensor line: name, level bar, reading and optional trend graph.
///
/// Laid out by hand (GTK order: label, bar, reading, graph) so the narrow bar
/// can shrink the graph to ~18 px and tighten the gaps instead of letting Qt
/// squeeze the reading or the level bar below a usable width. When even that
/// does not fit, the graph is hidden first — its history is kept, so it comes
/// back intact when the bar widens again.
class SensorRowWidget : public QWidget {
public:
    explicit SensorRowWidget(QWidget *parent = nullptr) : QWidget(parent) {
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    }

    void setParts(QLabel *name, BarMeter *bar, QLabel *value, Graph *graph,
                  const QStringList &columnNames, int valueChars, bool horizontal, int rowSpacing) {
        m_name = name;
        m_bar = bar;
        m_value = value;
        m_graph = graph;
        m_columnNames = columnNames;
        m_valueChars = std::max(1, valueChars);
        m_horizontal = horizontal;
        m_rowSpacing = std::max(0, rowSpacing);
        for (QWidget *widget : {static_cast<QWidget *>(name), static_cast<QWidget *>(bar),
                                static_cast<QWidget *>(value), static_cast<QWidget *>(graph)}) {
            if (widget && widget->parentWidget() != this)
                widget->setParent(this);
        }
        relayout();
    }

    void relayout() {
        if (!m_name || !m_value)
            return;
        m_name->ensurePolished();
        m_value->ensurePolished();

        const int w = width();
        const bool narrow = !m_horizontal && w > 0 && w < narrowContentWidth;
        const int spacing = narrow ? std::max(2, m_rowSpacing / 2) : m_rowSpacing;
        const int graphWidth = narrow ? 18 : 30;
        const int barMin = 10;

        // The name column fits the widest name sharing it, measured as text:
        // glyph widths differ, and rounding one of them cuts the last letter.
        const QFontMetricsF nameMetrics(m_name->font());
        qreal widest = nameMetrics.horizontalAdvance(QStringLiteral("xxx"));
        for (const QString &columnName : m_columnNames)
            widest = std::max(widest, nameMetrics.horizontalAdvance(columnName));
        const int measuredName = static_cast<int>(std::ceil(widest));
        const int valueWidth =
            m_value->fontMetrics().horizontalAdvance(QLatin1Char('0')) * m_valueChars + 2;
        if (m_value->minimumWidth() != valueWidth)
            m_value->setMinimumWidth(valueWidth);
        const int labelHeight = std::max(m_name->sizeHint().height(), m_value->sizeHint().height());
        const int barHeight = m_bar ? std::max(1, m_bar->minimumHeight()) : 0;
        const int graphHeight = m_graph ? std::max(1, m_graph->minimumHeight()) : 0;
        const int rowHeight = std::max({labelHeight, barHeight, graphHeight, 1});

        const int hintWidth = measuredName + spacing + (m_bar ? 40 + spacing : 0) + valueWidth +
                              (m_graph ? spacing + graphWidth : 0);
        if (hintWidth != m_hintWidth || rowHeight != m_hintHeight) {
            m_hintWidth = hintWidth;
            m_hintHeight = rowHeight;
            updateGeometry();
        }

        const int contentWidth = std::max(1, w > 0 ? w : hintWidth);

        int right = contentWidth;
        bool showGraph = m_graph != nullptr;
        if (m_graph) {
            const int required = measuredName + spacing + (m_bar ? barMin + spacing : 0) +
                                 valueWidth + spacing + graphWidth;
            if (required > contentWidth)
                showGraph = false;
            m_graph->setVisible(showGraph);
            if (showGraph) {
                const int width = std::min(graphWidth, contentWidth);
                m_graph->setGeometry(contentWidth - width, (rowHeight - graphHeight) / 2, width,
                                     graphHeight);
                right = contentWidth - width - spacing;
            }
        }

        if (!m_bar) {
            // Voltage: there is no level bar, so the reading gets the space
            // between the name and the graph.
            const int nameWidth =
                std::min(measuredName, std::max(0, right - valueWidth - spacing));
            m_name->setGeometry(0, 0, nameWidth, rowHeight);
            m_name->setVisible(nameWidth > 0);
            const int valueX = nameWidth > 0 ? nameWidth + spacing : 0;
            m_value->setGeometry(valueX, 0, std::max(0, right - valueX), rowHeight);
            return;
        }

        const int valueX = std::max(0, right - std::min(valueWidth, right));
        m_value->setGeometry(valueX, 0, std::min(valueWidth, right), rowHeight);

        const int barEnd = std::max(0, valueX - spacing);
        int nameWidth = std::min(measuredName, barEnd);
        if (barEnd - nameWidth < barMin) {
            // Keep a usable level bar; take the room from the label column.
            nameWidth = std::clamp(barEnd - spacing - barMin, 0, measuredName);
        }
        const int barX = nameWidth > 0 ? nameWidth + spacing : 0;
        const int barWidth = std::max(0, barEnd - barX);
        m_bar->setGeometry(barX, (rowHeight - barHeight) / 2, barWidth, barHeight);
        m_bar->setVisible(barWidth > 0);
        m_name->setGeometry(0, 0, nameWidth, rowHeight);
        m_name->setVisible(nameWidth > 0);
    }

    QSize sizeHint() const override { return QSize(m_hintWidth, m_hintHeight); }
    QSize minimumSizeHint() const override { return QSize(0, m_hintHeight); }

    void setRowSpacing(int spacing) {
        const int value = std::max(0, spacing);
        if (value == m_rowSpacing)
            return;
        m_rowSpacing = value;
        relayout();
    }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        relayout();
    }

private:
    QLabel *m_name = nullptr;
    BarMeter *m_bar = nullptr;
    QLabel *m_value = nullptr;
    Graph *m_graph = nullptr;
    QStringList m_columnNames;
    int m_valueChars = 3;
    bool m_horizontal = false;
    int m_rowSpacing = 4;
    int m_hintWidth = 60;
    int m_hintHeight = 16;
};

/// Parse a `#rrggbb` fill, falling back to the palette's red (alpha 0.9).
Rgba hexRgba(const std::string &hex, const Rgba &fallback) {
    const auto trimmed = QString::fromStdString(hex).trimmed();
    if (trimmed.size() == 7 && trimmed.startsWith(QLatin1Char('#'))) {
        const auto [r, g, b] = parseHex(trimmed.toStdString());
        return {r / 255.0, g / 255.0, b / 255.0, 0.9};
    }
    return fallback;
}

std::optional<Panel> buildSensors(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());

    auto *head = panelLabel(QStringLiteral("SENSORS"), "label");
    head->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    QWidget *headRow = titleRow(head, context, config.showIcon.value_or(true));
    if (!config.showLabel)
        headRow->hide();
    layout->addWidget(headRow);

    const Palette palette = context.theme.palette();
    const std::vector<TempSensor> &configured = context.config.temp.sensors;

    struct Spec {
        std::string label;
        SensorRowKind kind;
        Rgba color;
        std::optional<TempKey> key;
        double fanMax = 0.0;
    };
    std::vector<Spec> specs;
    if (configured.empty()) {
        specs.push_back({"cpu", SensorRowKind::Temp, palette.red,
                         TempKey{TempKey::Kind::Cpu, {}, {}}, 0.0});
        specs.push_back({"gpu", SensorRowKind::Temp, palette.violet,
                         TempKey{TempKey::Kind::Gpu, {}, {}}, 0.0});
        specs.push_back({"ssd", SensorRowKind::Temp, palette.cyan,
                         TempKey{TempKey::Kind::Ssd, {}, {}}, 0.0});
        specs.push_back({"fan", SensorRowKind::Fan, palette.amber,
                         TempKey{TempKey::Kind::Fan, {}, {}}, 0.0});
    } else {
        const Rgba defaults[] = {palette.red, palette.violet, palette.cyan, palette.green,
                                 palette.amber};
        for (std::size_t i = 0; i < configured.size(); ++i) {
            const TempSensor &sensor = configured[i];
            SensorRowKind kind = SensorRowKind::Temp;
            if (sensor.chip == AVG_CHIP)
                kind = SensorRowKind::Avg;
            else if (sensor.input.rfind("fan", 0) == 0)
                kind = SensorRowKind::Fan;
            else if (sensor.input.rfind("in", 0) == 0)
                kind = SensorRowKind::Voltage;

            std::string label = sensor.label;
            if (label.empty())
                label = kind == SensorRowKind::Avg ? "avg" : sensor.chip;
            const Rgba color =
                sensor.color.empty() ? defaults[i % std::size(defaults)]
                                     : hexRgba(sensor.color, palette.red);
            std::optional<TempKey> key;
            if (kind != SensorRowKind::Avg)
                key = TempKey{TempKey::Kind::Chip, sensor.chip, sensor.input};
            specs.push_back({std::move(label), kind, color, std::move(key), sensor.fanMax});
        }
    }

    // Assign snapshot indices in display order, skipping the average row.
    std::vector<TempKey> keys;
    std::vector<SensorRow> rows;
    std::vector<std::tuple<std::string, SensorRowKind, Rgba, int, double>> resolved;
    for (Spec &spec : specs) {
        int index = -1;
        if (spec.key) {
            keys.push_back(*spec.key);
            index = static_cast<int>(keys.size() - 1);
        }
        resolved.emplace_back(std::move(spec.label), spec.kind, spec.color, index, spec.fanMax);
    }

    // Align bars per group: temperatures and fans each share one name column.
    QStringList tempNames;
    QStringList fanNames;
    for (const auto &[label, kind, color, index, fanMax] : resolved)
        (kind == SensorRowKind::Fan ? fanNames : tempNames) << QString::fromStdString(label);

    for (const auto &[label, kind, color, index, fanMax] : resolved) {
        auto *rowWidget = new SensorRowWidget;
        auto *name = panelLabel(QString::fromStdString(label), "sub");
        name->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

        auto *value = panelLabel(QStringLiteral("--"), "value");
        value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        const int valueChars = kind == SensorRowKind::Fan ? 5
                               : kind == SensorRowKind::Voltage ? 6
                                                                : 3;
        value->setMinimumWidth(
            value->fontMetrics().horizontalAdvance(QStringLiteral("0")) * valueChars + 2);

        SensorRow entry;
        entry.row = rowWidget;
        entry.value = value;
        entry.index = index;
        entry.kind = kind;

        if (kind == SensorRowKind::Fan) {
            const double max = fanMax > 0.0 ? fanMax : fanMaxRpm;
            entry.bar = new BarMeter(meterHeight(context.config, context.theme), max, color);
            // Sensor rows carry explicit colors; do not recolor on theme switch.
            entry.bar->setProperty("alertBaseColor", colorVariant(color));
            entry.bar->setThemeStyle(context.theme);
            entry.bar->setThemeAssets(context.assets);
            entry.bar->setPanelKind(context.panelKind);
            meterFill(entry.bar, context.horizontal);
        } else if (kind != SensorRowKind::Voltage) {
            entry.bar = new BarMeter(meterHeight(context.config, context.theme), 100.0, color);
            // Sensor rows carry explicit colors; do not recolor on theme switch.
            entry.bar->setProperty("alertBaseColor", colorVariant(color));
            entry.bar->setThemeStyle(context.theme);
            entry.bar->setThemeAssets(context.assets);
            entry.bar->setPanelKind(context.panelKind);
            meterFill(entry.bar, context.horizontal);
        }

        if (kind != SensorRowKind::Fan && config.graph) {
            // Mini sensor graphs keep their compact size unless the panel sets one.
            const int height =
                config.graphHeight && *config.graphHeight > 0 ? *config.graphHeight : miniHeight;
            const double window =
                config.graphWindow && *config.graphWindow > 0.0 ? *config.graphWindow : context.config.graphDefaults.graphWindow;
            const double minSpan = kind == SensorRowKind::Voltage ? 0.1 : 6.0;
            entry.graph = new Graph(height, GraphScale::DynamicRange,
                                    context.config.bar.graphGamma, {{color, true}},
                                    std::max(0.1, config.interval), context.smooth, minSpan,
                                    window, graphBackground(context.theme));
            entry.graph->setThemeStyle(context.theme);
            entry.graph->setThemeAssets(context.assets);
            if (context.horizontal) {
                const int width = config.graphWidth && *config.graphWidth > 0
                                      ? *config.graphWidth
                                      : context.config.graphDefaults.graphWidth;
                entry.graph->setFixedWidth(width);
            }
            entry.graph->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        }

        // GTK order: label, bar, reading, trend graph.
        rowWidget->setParts(name, entry.bar, value, entry.graph,
                            kind == SensorRowKind::Fan ? fanNames : tempNames, valueChars,
                            context.horizontal, context.theme.metrics.rowSpacing);
        layout->addWidget(rowWidget);
        rows.push_back(entry);
    }

    auto *sampler = new TempSampler(TempRequest{keys, std::max(0.1, config.interval)}, root);
    auto live = std::make_shared<PanelConfig>(config);

    // Thresholds are panel-wide and are compared against each row in that
    // row's own units (degrees, rpm, volts). Missing readings clear the state.
    const auto render = [rows, live, theme = &context.theme](const QVector<double> &snapshot) {
        std::vector<double> temps;
        for (const SensorRow &row : rows) {
            if (row.kind == SensorRowKind::Avg)
                continue;
            const bool present =
                row.index >= 0 && row.index < snapshot.size() &&
                !std::isnan(snapshot[row.index]);
            if (!present) {
                row.value->setText(QStringLiteral("--"));
                applyAlertState(row.value, AlertLevel::None);
                applyMeterAlert(row.bar, AlertLevel::None, *theme);
                continue;
            }
            const double value = snapshot[row.index];
            switch (row.kind) {
            case SensorRowKind::Temp:
                row.value->setText(QStringLiteral("%1\u00B0").arg(std::lround(value)));
                temps.push_back(value);
                break;
            case SensorRowKind::Voltage:
                row.value->setText(QStringLiteral("%1V").arg(value, 0, 'f', 2));
                break;
            default:
                row.value->setText(QString::number(std::lround(value)));
                break;
            }
            setAlertState(row.value, row.bar, value, *live, *theme);
            if (row.bar)
                row.bar->setValue(value);
            if (row.graph)
                row.graph->push({value});
        }
        if (temps.empty()) {
            for (const SensorRow &row : rows) {
                if (row.kind == SensorRowKind::Avg) {
                    row.value->setText(QStringLiteral("--"));
                    applyAlertState(row.value, AlertLevel::None);
                    applyMeterAlert(row.bar, AlertLevel::None, *theme);
                }
            }
            return;
        }
        double sum = 0.0;
        for (double value : temps)
            sum += value;
        const double average = sum / static_cast<double>(temps.size());
        for (const SensorRow &row : rows) {
            if (row.kind != SensorRowKind::Avg)
                continue;
            row.value->setText(QStringLiteral("%1\u00B0").arg(std::lround(average)));
            setAlertState(row.value, row.bar, average, *live, *theme);
            if (row.bar)
                row.bar->setValue(average);
            if (row.graph)
                row.graph->push({average});
        }
    };
    QObject::connect(sampler, &TempSampler::snapshotReady, root,
                     [render](QVector<double> snapshot) { render(snapshot); });

    Panel panel;
    panel.widget = root;
    panel.interval = 3600.0; // the sampler thread drives updates
    panel.update = [] {};
    panel.refreshConfig = [live](const PanelConfig &pc) { *live = pc; };
    panel.refreshInterval = [](const PanelConfig &) -> std::optional<double> {
        return std::nullopt;
    };
    panel.setSmooth = [rows](bool smooth) {
        for (const SensorRow &row : rows) {
            if (row.graph)
                row.graph->setSmooth(smooth);
        }
    };
    panel.relayout = [rows, theme = &context.theme] {
        for (const SensorRow &row : rows) {
            if (!row.row)
                continue;
            row.row->setRowSpacing(theme->metrics.rowSpacing);
            row.row->relayout();
        }
    };
    return panel;
}

} // namespace

std::optional<Panel> buildMetricPanel(const PanelConfig &config, const PanelContext &context) {
    const std::string &kind = config.kind;
    if (kind == "cpu")
        return buildCpu(config, context);
    if (kind == "memory")
        return buildMemory(config, context);
    if (kind == "sensors")
        return buildSensors(config, context);
    if (kind == "gpu")
        return buildGpu(config, context);
    if (kind == "disk")
        return buildDisk(config, context);
    if (kind == "net")
        return buildNet(config, context);
    if (kind == "uptime")
        return buildUptime(config, context);
    if (kind == "keyboard")
        return buildKeyboard(config, context);
    if (kind == "cores")
        return buildCores(config, context);
    if (kind == "top")
        return buildTop(config, context);
    if (kind == "battery")
        return buildBattery(config, context);
    if (kind == "volume")
        return buildVolume(config, context);
    if (kind == "brightness")
        return buildBrightness(config, context);
    return std::nullopt;
}

} // namespace xerotop
