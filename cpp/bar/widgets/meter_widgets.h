// Reusable meters: a filled history graph, a single level bar, and a row of
// per-core vertical bars. Ported from src/widgets.rs with QPainter.

#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <optional>
#include <map>
#include <vector>

#include <QColor>
#include <QTimer>
#include <QWidget>

#include "palette.h"
#include "theme.h"

namespace xerotop {

class ThemeAssets;

enum class GraphScale {
    /// Fixed 0..max scale for meters that preserve an absolute ceiling.
    Fixed,
    /// Fixed 0 baseline with a recent-window peak.
    DynamicPeak,
    /// Recent min..max range with a little top headroom.
    DynamicRange,
};

struct GraphSeries {
    Rgba color;
    bool fill = true;
};

enum class GraphDataRole { None, In, Out };

/// gkrellm's krell frame mapping (src/krell.c): frame 0 only at value 0,
/// last frame only at full scale, and frames in between proportional to the
/// value. This keeps the default 4-frame panel krell pink at 0%, blue for
/// 1-99%, and red at 100%.
inline int krellFrameIndex(int frames, double fraction) {
    const int depth = std::max(1, frames);
    if (depth <= 1)
        return 0;
    const double value = std::clamp(fraction, 0.0, 1.0);
    if (value <= 0.0)
        return 0;
    if (value >= 1.0)
        return depth - 1;
    if (depth == 2)
        return 1;
    return 1 + static_cast<int>((depth - 2) * value);
}

/// Multi-series filled history chart with non-linear gamma and optional smooth
/// horizontal scrolling. The background is painted here (no stylesheet).
class Graph : public QWidget {
    Q_OBJECT

public:
    Graph(int height, GraphScale scale, double gamma, std::vector<GraphSeries> series,
          double intervalSeconds, bool smooth, double minSpan, double windowSeconds,
          QColor background, bool followThemeHeight = false, QWidget *parent = nullptr);

    /// Push one new value per series.
    void push(const std::vector<double> &values);

    /// Turn the per-frame scroll animation on/off without dropping history.
    void setSmooth(bool on);
    bool smooth() const { return m_timer.isActive(); }

    /// Update a series colour in place (theme switch) without dropping history.
    void setSeriesColor(std::size_t index, const Rgba &color);

    /// Apply the theme's chart background, grid and line style. When the graph
    /// follows the theme chart height (no per-panel `graph_height`), its fixed
    /// height is updated too. Data is never touched.
    void setThemeStyle(const Theme &theme);
    /// Image-surface source; may be null (tests, flat themes).
    void setThemeAssets(ThemeAssets *assets);
    /// Optional GKrellM-style data textures per series (in/out). When present,
    /// the series area is filled with the themed texture instead of a solid
    /// colour. Missing textures fall back to the solid fill.
    void setDataRoles(std::vector<GraphDataRole> roles);

    /// Draw `widget` over the chart instead of in the panel layout. The caller
    /// keeps ownership; pass null to detach it again (for example when a
    /// secondary reading moves back below the graph).
    void setOverlayWidget(QWidget *widget);

    /// Number of samples currently held in the longest series (tests use this
    /// to prove that a layout change preserved graph history).
    std::size_t sampleCount() const;

protected:
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    void layoutOverlay();

    struct Series {
        std::deque<double> values;
        Rgba color;
        bool fill = true;
    };

    std::vector<Series> m_series;
    std::deque<std::chrono::steady_clock::time_point> m_times;
    GraphScale m_scale;
    double m_gamma = 1.0;
    double m_minSpan = 0.0;
    double m_window = 60.0;
    double m_maxAge = 60.0;
    int m_capacity = 8;
    QColor m_background;
    QColor m_gridColor;
    std::optional<QColor> m_inGridColor;
    std::optional<QColor> m_outGridColor;
    bool m_gridTopBottom = false;
    int m_gridLines = 0;
    double m_gridWidth = 1.0;
    double m_lineWidth = 1.0;
    double m_fillOpacity = 0.35;
    bool m_followThemeHeight = false;
    ThemeAssets *m_assets = nullptr;
    std::optional<ThemeSurface> m_chartSurface;
    std::optional<ThemeSurface> m_chartInSurface;
    std::optional<ThemeSurface> m_chartOutSurface;
    std::vector<GraphDataRole> m_dataRoles;
    QWidget *m_overlay = nullptr;
    QTimer m_timer;
};

/// A single-level fill: rounded track plus a glossy gradient fill.
class BarMeter : public QWidget {
    Q_OBJECT

public:
    BarMeter(int height, double max, Rgba color, QWidget *parent = nullptr);

    void setValue(double value);
    /// Update the base series colour in place (theme switch).
    void setColor(const Rgba &color);

    /// Apply the theme meter style, track colour and optional indicator colour.
    void setThemeStyle(const Theme &theme);
    /// Resolve per-kind meter surfaces for this panel kind (e.g. "cpu", "memory").
    void setPanelKind(const std::string &kind);
    /// Image-surface source; may be null (tests, flat themes).
    void setThemeAssets(ThemeAssets *assets);
    /// Optional GKrellM-style data textures per series (in/out). When present,
    /// the series area is filled with the themed texture instead of a solid
    /// colour. Missing textures fall back to the solid fill.
    void setDataRoles(std::vector<GraphDataRole> roles);
    /// Update the level-bar height after a theme/config metrics change.
    void setMeterHeight(int height);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    double m_max = 100.0;
    double m_value = 0.0;
    Rgba m_color;
    MeterStyle m_style = MeterStyle::Glossy;
    QColor m_track;
    QColor m_indicator;
    ThemeAssets *m_assets = nullptr;
    std::optional<ThemeSurface> m_trackSurface;
    std::optional<ThemeSurface> m_indicatorSurface;
    std::string m_panelKind;
    std::optional<ThemeSurface> m_globalTrackSurface;
    std::optional<ThemeSurface> m_globalIndicatorSurface;
    std::map<std::string, ThemeSurface> m_trackByKind;
    std::map<std::string, ThemeSurface> m_indicatorByKind;
};

/// A row of small vertical bars — one per CPU core (conky-style), 0..100 each.
class CoresMeter : public QWidget {
    Q_OBJECT

public:
    CoresMeter(int height, Rgba color, QWidget *parent = nullptr);

    void setValues(std::vector<double> values);
    /// Update the base series colour in place (theme switch).
    void setColor(const Rgba &color);

    /// Apply the theme meter style/track and the theme chart height.
    void setThemeStyle(const Theme &theme);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::vector<double> m_values;
    Rgba m_color;
    MeterStyle m_style = MeterStyle::Glossy;
    QColor m_track;
    QColor m_indicator;
};

} // namespace xerotop
