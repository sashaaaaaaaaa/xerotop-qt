#include "chart_scale.h"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace xerotop {
namespace {

// GKrellM src/chart.c map_125_table / map_12357_table.
constexpr double kTable125[] = {
    1,       2,       5,        10,       20,       50,        100,       200,
    500,     1000,    2000,     5000,     10000,    20000,     50000,     100000,
    200000,  500000,  1000000,  2000000,  5000000,  10000000,  20000000,  50000000,
    100000000, 200000000, 500000000};

constexpr double kTable12357[] = {
    1,        2,        3,        5,        7,        10,        15,        20,
    30,       50,       70,       100,      150,      200,       300,       500,
    700,      1000,     1500,     2000,     3000,     5000,      7000,      10000,
    15000,    20000,    30000,    50000,    70000,    100000,    150000,    200000,
    300000,   500000,   700000,   1000000,  1500000,  2000000,   3000000,   5000000,
    7000000,  10000000, 15000000, 20000000, 30000000, 50000000,  70000000,  100000000,
    150000000, 200000000, 300000000, 500000000, 700000000};

constexpr int kFullScaleGrids = 5;  // FULL_SCALE_GRIDS
constexpr int kRecalibrateDraws = 10;

/// `set_auto_grid_resolution()`.
void setAutoGridResolution(GridScaleState &s, double maxval, const GridScaleConfig &c) {
    if (maxval <= s.base) {
        maxval = s.base;
    } else {
        s.peak = std::max(s.peak, maxval);
        const double candidate = std::floor(maxval / kFullScaleGrids);
        if (candidate > s.base)
            s.base = candidate;
    }
    s.maxvalAuto = maxval;
    if (c.fixedGrids > 0) {
        const double target = (c.stick ? s.peak : maxval) / c.fixedGrids;
        s.res = gridSequence(target, c.sequence125, c.minRes, c.maxRes, true);
    } else {
        s.res = gridSequence(s.base, c.sequence125, c.minRes, c.maxRes, false);
    }
    s.recalDelay = 0;
}

} // namespace

ChartKind chartKindFor(std::string_view panelKind) {
    if (panelKind == "cpu" || panelKind == "memory" || panelKind == "gpu")
        return ChartKind::Percent;
    if (panelKind == "net")
        return ChartKind::Net;
    if (panelKind == "disk")
        return ChartKind::Disk;
    return ChartKind::None;
}

ChartScaleMode scaleModeFor(ScaleProfile profile, ChartKind kind) {
    switch (profile) {
    case ScaleProfile::Current:
        return ChartScaleMode::Legacy;
    case ScaleProfile::Gkrellm:
        // GKrellM's memory chart plots swap I/O and its percentage monitors
        // are fixed-scale, so percent panels map to a fixed 0..100.
        if (kind == ChartKind::Percent)
            return ChartScaleMode::Fixed;
        if (kind == ChartKind::Net || kind == ChartKind::Disk)
            return ChartScaleMode::GridSnap;
        return ChartScaleMode::Legacy;
    case ScaleProfile::Krellix:
        if (kind == ChartKind::Percent)
            return ChartScaleMode::Fixed;
        if (kind == ChartKind::Net || kind == ChartKind::Disk)
            return ChartScaleMode::AdaptivePeak;
        return ChartScaleMode::Legacy;
    }
    return ChartScaleMode::Legacy;
}

std::optional<ScaleProfile> effectiveScaleProfile(const PanelConfig &panel, const BarConfig &bar,
                                                  const Theme &theme) {
    if (panel.graphScale)
        return panel.graphScale;
    if (bar.followThemeCharts.value_or(false) && theme.graph.scaleProfile)
        return theme.graph.scaleProfile;
    return std::nullopt;
}

ChartScale resolveChartScale(const PanelConfig &panel, const BarConfig &bar, const Theme &theme) {
    const auto profile = effectiveScaleProfile(panel, bar, theme);
    if (!profile)
        return {};
    ChartScale scale;
    scale.mode = scaleModeFor(*profile, chartKindFor(panel.kind));
    if (scale.mode != ChartScaleMode::Legacy) {
        if (panel.graphScaleMax && *panel.graphScaleMax > 0.0)
            scale.ceiling = *panel.graphScaleMax;
        if (panel.graphFixedGrids && *panel.graphFixedGrids > 0)
            scale.fixedGrids = *panel.graphFixedGrids;
    }
    return scale;
}

double gridSequence(double value, bool sequence125, double low, double high, bool roundUp) {
    const double *table = sequence125 ? kTable125 : kTable12357;
    const std::size_t size = sequence125 ? std::size(kTable125) : std::size(kTable12357);
    value = std::clamp(value, low, std::max(low, high));
    if (value < table[0])
        return table[0];
    if (value > table[size - 1])
        return table[size - 1];
    if (roundUp) {
        for (std::size_t i = 0; i < size; ++i) {
            if (value <= table[i])
                return table[i];
        }
    } else {
        for (std::size_t i = size; i-- > 0;) {
            if (value >= table[i])
                return table[i];
        }
    }
    return value;
}

GridScaleResult updateGridScale(GridScaleState &s, double maxval, const GridScaleConfig &c) {
    if (!s.primed) {
        s.res = std::max(1.0, c.initialRes);
        s.primed = true;
    }
    maxval = std::floor(std::max(0.0, maxval));

    if (maxval != s.maxvalAuto && (maxval > s.maxvalAuto || s.maxvalAuto != s.base)) {
        setAutoGridResolution(s, maxval, c);
    } else if (!c.stick && maxval < std::floor(s.base / kFullScaleGrids)) {
        if (++s.recalDelay >= kRecalibrateDraws) {
            s.peak = 0.0;
            s.base = 0.0;
            setAutoGridResolution(s, maxval, c);
        }
    } else {
        s.recalDelay = 0;
    }

    GridScaleResult result;
    result.res = s.res;
    if (c.fixedGrids > 0)
        result.max = s.res * c.fixedGrids;
    else
        result.max = maxval <= 0.0 ? s.res
                                   : (std::floor((maxval - 1.0) / s.res) + 1.0) * s.res;
    return result;
}

GridScaleConfig gridScaleConfigFor(ChartKind kind) {
    GridScaleConfig config;
    switch (kind) {
    case ChartKind::Net: // net.c: DEFAULT/MIN/MAX_GRID_RES
        config.initialRes = 20000.0;
        config.minRes = 5.0;
        config.maxRes = 500000000.0;
        break;
    case ChartKind::Disk: // disk.c
        config.initialRes = 2000.0;
        config.minRes = 10.0;
        config.maxRes = 100000000.0;
        break;
    default:
        break;
    }
    return config;
}

double chartUnitFor(ChartKind kind) {
    return kind == ChartKind::Net || kind == ChartKind::Disk ? 1024.0 : 1.0;
}

double updateAdaptivePeak(AdaptivePeakState &s, double sample, double floorValue) {
    s.max = std::max(floorValue,
                     std::max(s.max * kAdaptiveDecay, std::max(0.0, sample) * kAdaptiveGrow));
    return s.max;
}

} // namespace xerotop
