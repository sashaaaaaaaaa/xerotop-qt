#include "meter_widgets.h"

#include <algorithm>
#include <cmath>
#include <limits>

#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>

#include "../theme_assets.h"

namespace xerotop {
namespace {

constexpr double rangeHeadroom = 0.18;
constexpr int smoothFps = 24;

QColor toColor(const Rgba &rgba) {
    QColor color = QColor::fromRgbF(rgba.r, rgba.g, rgba.b, rgba.a);
    return color;
}

QColor trackColor(const ThemeMeter &meter) {
    return toColor(rgbaFromHex(meter.track, std::clamp(meter.trackOpacity, 0.0, 1.0)));
}

QColor indicatorColor(const ThemeMeter &meter, const Rgba &fallback) {
    if (meter.indicator.empty())
        return toColor(fallback);
    return toColor(rgbaFromHex(meter.indicator, fallback.a));
}

bool overlayAtTop(OverlayTextCorner corner) {
    return corner == OverlayTextCorner::TopLeft || corner == OverlayTextCorner::TopCenter ||
           corner == OverlayTextCorner::TopRight;
}

int overlayX(OverlayTextCorner corner, const QRect &area, int width) {
    const bool left = corner == OverlayTextCorner::TopLeft || corner == OverlayTextCorner::BottomLeft;
    const bool center =
        corner == OverlayTextCorner::TopCenter || corner == OverlayTextCorner::BottomCenter;
    if (left)
        return area.left();
    if (center)
        return area.left() + (area.width() - width) / 2;
    return area.right() - width + 1;
}

Qt::Alignment overlayAlignment(OverlayTextCorner corner, Qt::Alignment fallback) {
    if (corner == OverlayTextCorner::Auto)
        return fallback;
    if (corner == OverlayTextCorner::TopLeft || corner == OverlayTextCorner::BottomLeft)
        return Qt::AlignLeft | Qt::AlignVCenter;
    if (corner == OverlayTextCorner::TopCenter || corner == OverlayTextCorner::BottomCenter)
        return Qt::AlignHCenter | Qt::AlignVCenter;
    return Qt::AlignRight | Qt::AlignVCenter;
}

/// Clockwise rounded rectangle with a uniform radius.
QPainterPath roundedRect(const QRectF &rect, double radius) {
    const double r = std::max(0.0, std::min(radius, std::min(rect.width(), rect.height()) / 2.0));
    QPainterPath path;
    path.addRoundedRect(rect, r, r);
    return path;
}

} // namespace

Graph::Graph(int height, GraphScale scale, double gamma, std::vector<GraphSeries> series,
             double intervalSeconds, bool smooth, double minSpan, double windowSeconds,
             QColor background, bool followThemeHeight, QWidget *parent)
    : QWidget(parent),
      m_scale(scale),
      m_legacyScale(scale),
      m_legacyGamma(gamma > 0.0 ? gamma : 1.0),
      m_gamma(gamma > 0.0 ? gamma : 1.0),
      m_minSpan(std::max(0.0, minSpan)),
      m_window(windowSeconds > 0.0 ? windowSeconds : 60.0),
      m_background(std::move(background)),
      m_followThemeHeight(followThemeHeight) {
    const double interval = std::max(0.05, intervalSeconds);
    m_capacity = std::clamp(static_cast<int>(std::ceil(m_window / interval)) + 2, 8, 2048);
    m_maxAge = m_window + interval * 2.0;

    for (GraphSeries &spec : series)
        m_series.push_back(Series{{}, spec.color, spec.fill});

    setFixedHeight(height);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAttribute(Qt::WA_OpaquePaintEvent, false);

    m_timer.setInterval(1000 / smoothFps);
    m_timer.setTimerType(Qt::PreciseTimer);
    connect(&m_timer, &QTimer::timeout, this, qOverload<>(&QWidget::update));
    setSmooth(smooth);
}

void Graph::setStacked(bool on) {
    if (m_stacked == on)
        return;
    m_stacked = on;
    resetScaleState();
    update();
}

void Graph::setSmooth(bool on) {
    if (on && !m_timer.isActive())
        m_timer.start();
    else if (!on && m_timer.isActive()) {
        m_timer.stop();
        update();
    }
}

void Graph::setSeriesColor(std::size_t index, const Rgba &color) {
    if (index >= m_series.size() || m_series[index].color == color)
        return;
    m_series[index].color = color;
    update();
}

void Graph::setThemeStyle(const Theme &theme) {
    m_background = toColor(rgbaFromHex(theme.graphBackground, theme.graphBackgroundOpacity));
    m_gridColor = toColor(rgbaFromHex(theme.graph.gridColor, theme.graph.gridOpacity));
    m_inGridColor = theme.graph.inGridColor.empty()
                        ? std::nullopt
                        : std::optional<QColor>(toColor(rgbaFromHex(theme.graph.inGridColor, 1.0)));
    m_outGridColor =
        theme.graph.outGridColor.empty()
            ? std::nullopt
            : std::optional<QColor>(toColor(rgbaFromHex(theme.graph.outGridColor, 1.0)));
    m_gridTopBottom = theme.graph.gridTopBottom;
    m_gridLines = std::max(0, theme.metrics.chartGridLines);
    m_gridWidth = std::max(1, theme.metrics.chartGridWidth);
    m_lineWidth = std::max(1, theme.graph.lineWidth);
    m_fillOpacity = std::clamp(theme.graph.fillOpacity, 0.0, 1.0);
    m_chartSurface = theme.surfaces.chart;
    m_gridSurface = theme.surfaces.grid;
    m_chartInSurface = theme.surfaces.chartIn;
    m_chartOutSurface = theme.surfaces.chartOut;
    if (m_followThemeHeight) {
        const int height = std::max(1, theme.metrics.chartHeight);
        if (minimumHeight() != height)
            setFixedHeight(height);
    }
    update();
}

void Graph::setDataRoles(std::vector<GraphDataRole> roles) {
    m_dataRoles = std::move(roles);
    update();
}

void Graph::setThemeAssets(ThemeAssets *assets) { m_assets = assets; }

void Graph::setOverlayWidget(QWidget *widget) {
    if (m_overlay == widget) {
        layoutOverlay();
        return;
    }
    if (m_overlay) {
        if (auto *label = qobject_cast<QLabel *>(m_overlay))
            label->setAlignment(m_overlayAlignment);
        m_overlay->hide();
    }
    m_overlay = widget;
    if (!m_overlay)
        return;
    if (auto *label = qobject_cast<QLabel *>(m_overlay))
        m_overlayAlignment = label->alignment();
    else
        m_overlayAlignment = Qt::AlignLeft | Qt::AlignVCenter;
    m_overlay->setParent(this);
    m_overlay->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_overlay->show();
    m_overlay->raise();
    layoutOverlay();
}

void Graph::setOverlayCorner(OverlayTextCorner corner) {
    if (m_overlayCorner == corner)
        return;
    m_overlayCorner = corner;
    layoutOverlay();
}

void Graph::layoutOverlay() {
    if (!m_overlay)
        return;
    // `auto` reproduces the historical full-width bottom row; explicit corners
    // use a compact label row so the requested edge is unambiguous. The label's
    // original alignment is restored whenever the overlay goes away or reverts.
    if (auto *label = qobject_cast<QLabel *>(m_overlay)) {
        const Qt::Alignment alignment = overlayAlignment(m_overlayCorner, m_overlayAlignment);
        if (label->alignment() != alignment)
            label->setAlignment(alignment);
    }
    const QRect area = rect().adjusted(4, 0, -4, 0);
    const QSize hint = m_overlay->sizeHint();
    const int height = std::min(area.height(), std::max(1, hint.height()));
    if (m_overlayCorner == OverlayTextCorner::Auto) {
        m_overlay->setGeometry(area.left(), area.bottom() - height + 1, area.width(), height);
        return;
    }
    const int width = std::min(area.width(), std::max(1, hint.width()));
    const int x = overlayX(m_overlayCorner, area, width);
    const int y = overlayAtTop(m_overlayCorner) ? area.top() : area.bottom() - height + 1;
    m_overlay->setGeometry(x, y, width, height);
}

double Graph::stackedTotalAt(std::size_t index) const {
    double total = 0.0;
    for (const Series &series : m_series) {
        if (index < series.values.size())
            total += series.values[index];
    }
    return total;
}

double Graph::windowMax() const {
    double peak = 0.0;
    if (m_stacked) {
        std::size_t n = 0;
        for (const Series &series : m_series)
            n = std::max(n, series.values.size());
        for (std::size_t i = 0; i < n; ++i)
            peak = std::max(peak, stackedTotalAt(i));
        return peak;
    }
    for (const Series &series : m_series) {
        for (double value : series.values)
            peak = std::max(peak, value);
    }
    return peak;
}

void Graph::resetScaleState() {
    m_grid = GridScaleState{};
    m_adaptive = AdaptivePeakState{};
    m_gridConfig = gridScaleConfigFor(m_kind);
    m_gridConfig.fixedGrids = m_fixedGrids;
    m_unit = chartUnitFor(m_kind);
    m_gridResult = updateGridScale(m_grid, 0.0, m_gridConfig);
    if (m_scale == GraphScale::GridSnap) {
        m_gridResult = updateGridScale(m_grid, windowMax() * m_unit, m_gridConfig);
    } else if (m_scale == GraphScale::AdaptivePeak) {
        // Replay the held history so a switch looks like the chart always
        // used this profile.
        std::size_t n = 0;
        for (const Series &series : m_series)
            n = std::max(n, series.values.size());
        for (std::size_t i = 0; i < n; ++i) {
            double sample = 0.0;
            if (m_stacked) {
                sample = stackedTotalAt(i);
            } else {
                for (const Series &series : m_series) {
                    if (i < series.values.size())
                        sample = std::max(sample, series.values[i]);
                }
            }
            updateAdaptivePeak(m_adaptive, sample * m_unit);
        }
    }
}

void Graph::advanceScaleState() {
    if (m_scale == GraphScale::GridSnap) {
        m_gridResult = updateGridScale(m_grid, windowMax() * m_unit, m_gridConfig);
    } else if (m_scale == GraphScale::AdaptivePeak) {
        double sample = 0.0;
        std::size_t last = 0;
        for (const Series &series : m_series)
            last = std::max(last, series.values.size());
        if (last > 0) {
            if (m_stacked) {
                sample = stackedTotalAt(last - 1);
            } else {
                for (const Series &series : m_series) {
                    if (!series.values.empty())
                        sample = std::max(sample, series.values.back());
                }
            }
        }
        updateAdaptivePeak(m_adaptive, sample * m_unit);
    }
}

void Graph::setChartScale(const ChartScale &scale, ChartKind kind) {
    GraphScale target = m_legacyScale;
    switch (scale.mode) {
    case ChartScaleMode::Legacy: target = m_legacyScale; break;
    case ChartScaleMode::Fixed: target = GraphScale::Fixed; break;
    case ChartScaleMode::GridSnap: target = GraphScale::GridSnap; break;
    case ChartScaleMode::AdaptivePeak: target = GraphScale::AdaptivePeak; break;
    }
    const bool active = scale.mode != ChartScaleMode::Legacy;
    const double ceiling = active ? std::max(0.0, scale.ceiling) : 0.0;
    const ChartKind newKind = active ? kind : ChartKind::None;
    const int fixedGrids = active && scale.fixedGrids > 0 ? scale.fixedGrids : 0;
    if (target == m_scale && active == m_profileActive && ceiling == m_ceiling &&
        newKind == m_kind && fixedGrids == m_fixedGrids)
        return;
    m_scale = target;
    m_profileActive = active;
    m_ceiling = ceiling;
    m_kind = newKind;
    m_fixedGrids = fixedGrids;
    // Profiles are linear (GKrellM and krellix charts have no gamma); the
    // construction-time gamma only returns with the construction-time scale.
    m_gamma = active ? 1.0 : m_legacyGamma;
    resetScaleState();
    update();
}

double Graph::scaleTop() const {
    double top = 1.0;
    switch (m_scale) {
    case GraphScale::Fixed:
        top = 100.0;
        break;
    case GraphScale::GridSnap:
        top = m_gridResult.max / m_unit;
        break;
    case GraphScale::AdaptivePeak:
        top = std::max(m_adaptive.max, kAdaptiveFloorBytes) / m_unit;
        break;
    default:
        break;
    }
    if (m_ceiling > 0.0)
        top = std::min(top, m_ceiling);
    return top;
}

double Graph::gridSpacing() const {
    if (m_scale == GraphScale::GridSnap)
        return m_gridResult.res / m_unit;
    if (m_scale == GraphScale::Fixed && m_fixedGrids > 0)
        return scaleTop() / m_fixedGrids;
    return 0.0;
}

std::size_t Graph::sampleCount() const {
    std::size_t count = 0;
    for (const Series &series : m_series)
        count = std::max(count, series.values.size());
    return count;
}

void Graph::push(const std::vector<double> &values) {
    const auto now = std::chrono::steady_clock::now();
    m_times.push_back(now);
    for (std::size_t i = 0; i < m_series.size(); ++i) {
        const double value = i < values.size() ? std::max(0.0, values[i]) : 0.0;
        m_series[i].values.push_back(value);
    }
    const auto maxAge = std::chrono::duration<double>(m_maxAge);
    while (m_times.size() > static_cast<std::size_t>(m_capacity) ||
           (m_times.size() > 2 && now - m_times.front() > maxAge)) {
        m_times.pop_front();
        for (Series &series : m_series)
            series.values.pop_front();
    }
    advanceScaleState();
    update();
}

void Graph::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    layoutOverlay();
}

void Graph::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    bool themedBackground = false;
    if (m_assets && m_chartSurface)
        themedBackground = m_assets->paint(painter, QRectF(rect()), *m_chartSurface);
    if (!themedBackground)
        painter.fillRect(rect(), m_background);

    const double chartWidth = this->width();
    const double chartHeight = this->height();

    // GKrellM's `bg_grid` is a short strip stretched across the chart and
    // stamped at every grid row. Its natural height is capped at two rows, as
    // in gkrellm; packs without the artwork keep the solid-colour grid lines.
    double gridStripHeight = m_gridWidth;
    bool gridArtAvailable = false;
    if (m_assets && m_gridSurface) {
        const auto imageSize = m_assets->imageSize(*m_gridSurface);
        if (imageSize.height() > 0)
            gridStripHeight = std::clamp(imageSize.height(), 1, 2);
        gridArtAvailable = m_assets->has(*m_gridSurface) &&
                           m_assets->effectiveOpacity(*m_gridSurface) > 0.0;
    }
    const auto paintGridRow = [&](double y) {
        bool painted = false;
        if (gridArtAvailable)
            painted = m_assets->paint(painter, QRectF(0.0, y, chartWidth, gridStripHeight),
                                      *m_gridSurface);
        if (!painted) {
            painter.setPen(QPen(m_gridColor, m_gridWidth));
            painter.drawLine(QPointF(0.0, y), QPointF(chartWidth, y));
        }
    };

    // GKrellM's normal grid mode includes the top and bottom lines; restrained
    // mode (and xerotop's historical look) only draws interior divisions.
    std::vector<double> gridYs;
    const bool scaleDerivedGrid =
        m_scale == GraphScale::GridSnap || (m_scale == GraphScale::Fixed && m_fixedGrids > 0);
    if (scaleDerivedGrid && m_gridLines > 0) {
        // GKrellM draws a line at every multiple of the grid resolution, so
        // the lines show the scale instead of a fixed number of divisions.
        const double top = scaleTop();
        const double spacing = gridSpacing();
        if (m_gridTopBottom)
            gridYs.push_back(0.0);
        if (spacing > 0.0 && top > 0.0) {
            for (int k = 1; k <= 64 && k * spacing < top - 1e-9; ++k)
                gridYs.push_back(chartHeight * (1.0 - k * spacing / top));
        }
        if (m_gridTopBottom)
            gridYs.push_back(chartHeight - 1.0);
        for (double y : gridYs)
            paintGridRow(y);
    } else if (m_gridLines > 0) {
        if (m_gridTopBottom) {
            // GKrellM's normal mode draws the first and last rows, not a line
            // just outside the chart.
            for (int i = 0; i <= m_gridLines; ++i)
                gridYs.push_back((chartHeight - 1.0) * i / m_gridLines);
        } else {
            for (int i = 1; i <= m_gridLines; ++i)
                gridYs.push_back(chartHeight * i / (m_gridLines + 1.0));
        }
        for (double y : gridYs)
            paintGridRow(y);
    }

    std::size_t n = m_times.size();
    for (const Series &series : m_series)
        n = std::min(n, series.values.size());
    if (n == 0)
        return;

    const double width = chartWidth;
    const double height = chartHeight;

    double lo = 0.0;
    double hi = 1.0;
    switch (m_scale) {
    case GraphScale::Fixed: {
        // Absolute 0..100 percentage graphs (optionally capped by a profile
        // ceiling).
        lo = 0.0;
        hi = scaleTop();
        break;
    }
    case GraphScale::GridSnap:
    case GraphScale::AdaptivePeak: {
        lo = 0.0;
        hi = scaleTop();
        break;
    }
    case GraphScale::DynamicPeak: {
        double peak = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            if (m_stacked) {
                peak = std::max(peak, stackedTotalAt(i));
            } else {
                for (const Series &series : m_series)
                    peak = std::max(peak, series.values[i]);
            }
        }
        lo = 0.0;
        hi = std::max(peak * 1.15, 1e-9);
        break;
    }
    case GraphScale::DynamicRange: {
        double low = std::numeric_limits<double>::infinity();
        double high = -std::numeric_limits<double>::infinity();
        if (m_stacked) {
            low = 0.0;
            for (std::size_t i = 0; i < n; ++i)
                high = std::max(high, stackedTotalAt(i));
        } else {
            for (const Series &series : m_series)
                for (std::size_t i = 0; i < n; ++i) {
                    low = std::min(low, series.values[i]);
                    high = std::max(high, series.values[i]);
                }
        }
        const double span = high - low;
        if (span > 1e-6)
            high += span * rangeHeadroom;
        lo = low;
        hi = high;
        break;
    }
    }

    if (m_minSpan > 0.0 && !m_profileActive && hi - lo < m_minSpan) {
        const double middle = (lo + hi) / 2.0;
        lo = middle - m_minSpan / 2.0;
        hi = middle + m_minSpan / 2.0;
    }
    const double span = hi - lo;
    const auto yof = [&](double value) {
        if (span < 1e-6)
            return height;
        const double normalized = std::clamp((value - lo) / span, 0.0, 1.0);
        return height - std::pow(normalized, m_gamma) * height;
    };

    const auto now = std::chrono::steady_clock::now();
    const auto xof = [&](std::size_t index) {
        const double age =
            std::chrono::duration<double>(now - m_times[index]).count();
        return width - (age / m_window) * width;
    };
    const auto valueAt = [&](std::size_t s, std::size_t i) {
        return i < m_series[s].values.size() ? m_series[s].values[i] : 0.0;
    };
    const auto lowerAt = [&](std::size_t s, std::size_t i) {
        double total = 0.0;
        for (std::size_t j = 0; j < s; ++j)
            total += valueAt(j, i);
        return total;
    };
    const auto topAt = [&](std::size_t s, std::size_t i) {
        return m_stacked ? lowerAt(s, i) + valueAt(s, i) : valueAt(s, i);
    };
    const auto baseY = [&](std::size_t s, std::size_t i) {
        return m_stacked ? yof(lowerAt(s, i)) : height;
    };

    painter.save();
    painter.setClipRect(QRectF(0.0, 0.0, width, height));

    for (std::size_t s = 0; s < m_series.size(); ++s) {
        const Series &series = m_series[s];
        const QColor color = toColor(series.color);
        const double firstX = xof(0);
        const double firstY = yof(topAt(s, 0));
        const double firstBaseY = baseY(s, 0);
        const double lastY = yof(topAt(s, n - 1));
        const double lastBaseY = baseY(s, n - 1);

        if (series.fill) {
            QPainterPath area;
            area.moveTo(firstX, firstBaseY);
            area.lineTo(firstX, firstY);
            for (std::size_t i = 1; i < n; ++i)
                area.lineTo(xof(i), yof(topAt(s, i)));
            area.lineTo(width, lastY);
            area.lineTo(width, lastBaseY);
            if (m_stacked) {
                for (std::size_t i = n - 1; i > 0; --i)
                    area.lineTo(xof(i - 1), yof(lowerAt(s, i - 1)));
            }
            area.closeSubpath();

            bool textured = false;
            const GraphDataRole role =
                s < m_dataRoles.size() ? m_dataRoles[s] : GraphDataRole::None;
            const ThemeSurface *dataSurface = nullptr;
            if (role == GraphDataRole::In && m_chartInSurface)
                dataSurface = &*m_chartInSurface;
            else if (role == GraphDataRole::Out && m_chartOutSurface)
                dataSurface = &*m_chartOutSurface;
            if (m_assets && dataSurface) {
                if (const QPixmap *pix = m_assets->pixmap(*dataSurface)) {
                    const double opacity = m_assets->effectiveOpacity(*dataSurface);
                    if (opacity > 0.0) {
                        painter.save();
                        painter.setOpacity(painter.opacity() * opacity);
                        painter.fillPath(area, QBrush(*pix));
                        painter.restore();
                        textured = true;
                    }
                }
            }
            if (!textured) {
                QColor fill = color;
                fill.setAlphaF(color.alphaF() * m_fillOpacity);
                painter.fillPath(area, fill);
            }
        }

        QPainterPath line;
        if (firstX > 0.5) {
            line.moveTo(firstX, firstBaseY);
            line.lineTo(firstX, firstY);
        } else {
            line.moveTo(firstX, firstY);
        }
        for (std::size_t i = 1; i < n; ++i)
            line.lineTo(xof(i), yof(topAt(s, i)));
        line.lineTo(width, lastY);
        painter.setPen(QPen(color, m_lineWidth));
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(line);

        // Where the trace crosses a grid line, GKrellM draws it in the grid
        // variant of the in/out colour so the line stays readable on dense
        // charts. Clip a narrow band around each grid line and repaint only
        // this series' path there.
        const GraphDataRole role =
            s < m_dataRoles.size() ? m_dataRoles[s] : GraphDataRole::None;
        const std::optional<QColor> gridTint =
            role == GraphDataRole::Out ? m_outGridColor : m_inGridColor;
        if (gridTint && !gridYs.empty()) {
            const double band = std::max(2.0, m_gridWidth + 1.0);
            painter.save();
            painter.setPen(QPen(*gridTint, m_lineWidth));
            for (double y : gridYs) {
                painter.setClipRect(QRectF(0.0, y - band / 2.0, width, band));
                painter.drawPath(line);
            }
            painter.restore();
        }
    }
    painter.restore();
}

BarMeter::BarMeter(int height, double max, Rgba color, QWidget *parent)
    : QWidget(parent), m_max(max > 0.0 ? max : 100.0), m_color(color) {
    m_track = QColor(255, 255, 255, 26);
    m_indicator = toColor(color);
    setFixedHeight(height);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void BarMeter::setValue(double value) {
    m_value = value;
    update();
}

void BarMeter::setColor(const Rgba &color) {
    if (m_color == color)
        return;
    m_color = color;
    // Keep the indicator in sync for the no-theme-indicator case; a following
    // setThemeStyle() re-resolves it (and will honour an explicit theme color).
    m_indicator = toColor(color);
    update();
}

void BarMeter::setIndicatorColor(const Rgba &color) {
    m_indicator = toColor(color);
    update();
}

static std::optional<ThemeSurface> resolveMeterSurface(
    const std::string &kind,
    const std::map<std::string, ThemeSurface> &byKind,
    const std::optional<ThemeSurface> &global) {
    if (!kind.empty()) {
        if (auto it = byKind.find(kind); it != byKind.end())
            return it->second;
    }
    return global;
}

void BarMeter::setThemeStyle(const Theme &theme) {
    m_style = theme.meter.style;
    m_track = trackColor(theme.meter);
    m_indicator = indicatorColor(theme.meter, m_color);
    m_globalTrackSurface = theme.surfaces.meterTrack;
    m_globalIndicatorSurface = theme.surfaces.meterIndicator;
    m_trackByKind = theme.surfaces.meterTrackByKind;
    m_indicatorByKind = theme.surfaces.meterIndicatorByKind;
    m_trackSurface = resolveMeterSurface(m_panelKind, m_trackByKind, m_globalTrackSurface);
    m_indicatorSurface =
        resolveMeterSurface(m_panelKind, m_indicatorByKind, m_globalIndicatorSurface);
    update();
}

void BarMeter::setPanelKind(const std::string &kind) {
    if (m_panelKind == kind)
        return;
    m_panelKind = kind;
    m_trackSurface = resolveMeterSurface(m_panelKind, m_trackByKind, m_globalTrackSurface);
    m_indicatorSurface =
        resolveMeterSurface(m_panelKind, m_indicatorByKind, m_globalIndicatorSurface);
    update();
}

void BarMeter::setThemeAssets(ThemeAssets *assets) { m_assets = assets; }

void BarMeter::setMeterHeight(int height) {
    const int value = std::max(1, height);
    if (minimumHeight() != value)
        setFixedHeight(value);
}

void BarMeter::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    const QRectF rect(0.0, 0.0, width(), height());
    bool themedTrack = false;
    if (m_assets && m_trackSurface)
        themedTrack = m_assets->paint(painter, rect, *m_trackSurface);
    if (!themedTrack)
        painter.fillPath(roundedRect(rect, height() / 2.0), m_track);

    const double fraction = std::clamp(m_value / m_max, 0.0, 1.0);
    const double fillWidth = width() * fraction;
    const QColor base = m_indicator.isValid() ? m_indicator : toColor(m_color);
    if (m_style == MeterStyle::Slider) {
        if (m_indicatorSurface && m_assets) {
            const int frames = std::max(1, m_indicatorSurface->frames);
            const int frame = krellFrameIndex(frames, fraction);
            if (m_assets->paintFrameAtFraction(painter, fraction, width(), height(),
                                               *m_indicatorSurface, frame))
                return;
        }
        const double notchWidth = std::max(2, width() / 24);
        const double x = fraction * std::max(0.0, width() - notchWidth);
        painter.fillRect(QRectF(x, 0.0, notchWidth, height()), base);
        return;
    }
    if (fillWidth <= 0.5)
        return;

    const QRectF fillRect(0.0, 0.0, fillWidth, height());
    const double radius = height() / 2.0;

    if (m_assets && m_indicatorSurface) {
        const int frames = std::max(1, m_indicatorSurface->frames);
        const int frame = krellFrameIndex(frames, fraction);
        if (m_assets->paintFrame(painter, fillRect, *m_indicatorSurface, frame))
            return;
    }

    switch (m_style) {
    case MeterStyle::Glossy: {
        const auto lite = [](double c) { return std::min(1.0, c + (1.0 - c) * 0.55); };
        QLinearGradient gradient(0.0, 0.0, 0.0, height());
        gradient.setColorAt(0.0, QColor::fromRgbF(lite(base.redF()), lite(base.greenF()),
                                                  lite(base.blueF()), base.alphaF()));
        gradient.setColorAt(0.5, base);
        gradient.setColorAt(1.0, QColor::fromRgbF(base.redF() * 0.55, base.greenF() * 0.55,
                                                  base.blueF() * 0.55, base.alphaF()));
        painter.fillPath(roundedRect(fillRect, radius), gradient);
        break;
    }
    case MeterStyle::Flat:
        painter.fillPath(roundedRect(fillRect, radius), base);
        break;
    case MeterStyle::Slider:
        break;
    case MeterStyle::Krell: {
        // Hard-edged neon: solid core plus a bright 1 px top edge.
        painter.fillPath(roundedRect(fillRect, radius), base);
        QColor edge = base.lighter(150);
        edge.setAlphaF(base.alphaF());
        painter.fillRect(QRectF(1.0, 1.0, std::max(0.0, fillWidth - 2.0), 1.0), edge);
        break;
    }
    }
}

CoresMeter::CoresMeter(int height, Rgba color, QWidget *parent) : QWidget(parent), m_color(color) {
    m_track = QColor(255, 255, 255, 20);
    m_indicator = toColor(color);
    setFixedHeight(height);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void CoresMeter::setValues(std::vector<double> values) {
    m_values = std::move(values);
    update();
}

void CoresMeter::setColor(const Rgba &color) {
    m_color = color;
    m_indicator = toColor(color);
    update();
}

void CoresMeter::setThemeStyle(const Theme &theme) {
    m_style = theme.meter.style;
    m_track = trackColor(theme.meter);
    m_indicator = indicatorColor(theme.meter, m_color);
    if (minimumHeight() != std::max(1, theme.metrics.chartHeight))
        setFixedHeight(std::max(1, theme.metrics.chartHeight));
    update();
}

void CoresMeter::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const int n = static_cast<int>(m_values.size());
    if (n == 0)
        return;

    const double width = this->width();
    const double height = this->height();
    const double gap = n > 24 ? 1.0 : 2.0;
    const double barWidth = std::max(1.0, (width - gap * (n - 1)) / n);
    const QColor base = m_indicator.isValid() ? m_indicator : toColor(m_color);

    for (int i = 0; i < n; ++i) {
        const double x = i * (barWidth + gap);
        painter.fillRect(QRectF(x, 0.0, barWidth, height), m_track);

        const double fillHeight = height * std::clamp(m_values[i] / 100.0, 0.0, 1.0);
        if (fillHeight <= 0.5)
            continue;
        const QRectF fillRect(x, height - fillHeight, barWidth, fillHeight);
        switch (m_style) {
        case MeterStyle::Glossy: {
            const auto lite = [](double c) { return std::min(1.0, c + (1.0 - c) * 0.5); };
            QLinearGradient gradient(0.0, height - fillHeight, 0.0, height);
            gradient.setColorAt(0.0, QColor::fromRgbF(lite(base.redF()), lite(base.greenF()),
                                                      lite(base.blueF()), base.alphaF()));
            gradient.setColorAt(1.0, QColor::fromRgbF(base.redF() * 0.6, base.greenF() * 0.6,
                                                      base.blueF() * 0.6, base.alphaF()));
            painter.fillRect(fillRect, gradient);
            break;
        }
        case MeterStyle::Flat:
            painter.fillRect(fillRect, base);
            break;
        case MeterStyle::Slider:
            // Core meters deliberately retain vertical fill semantics.
            painter.fillRect(fillRect, base);
            break;
        case MeterStyle::Krell: {
            painter.fillRect(fillRect, base);
            QColor edge = base.lighter(150);
            edge.setAlphaF(base.alphaF());
            painter.fillRect(QRectF(x, height - fillHeight, barWidth, 1.0), edge);
            break;
        }
        }
    }
}

} // namespace xerotop
