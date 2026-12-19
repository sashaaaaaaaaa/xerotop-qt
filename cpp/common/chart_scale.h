// Opt-in GKrellM/krellix chart scaling. Everything here is std-only so the
// profile resolution and the scale math can be unit-tested without Qt.
//
// Nothing in this header changes behavior by itself: a chart only leaves its
// historical scaling when a panel sets `graph_scale`, or when the user enabled
// `[bar] follow_theme_charts` and the active theme carries a
// `[graph] scale_profile`. See PLAN.md ("Chart scaling").

#pragma once

#include <optional>
#include <string_view>

#include "config.h"
#include "theme.h"

namespace xerotop {

/// What a chart panel measures. Only these kinds have a source-app scaling
/// rule; every other graph (sensors, weather, ...) keeps its own scaling.
enum class ChartKind {
    None,
    /// Absolute 0..100 percentages: cpu, memory, gpu.
    Percent,
    /// Throughput in KiB/s.
    Net,
    Disk,
};

/// How a chart maps values to height once a profile is active.
enum class ChartScaleMode {
    /// Today's per-panel scaling (`DynamicRange`, ...). Not a profile.
    Legacy,
    /// 0..100, never rescaled.
    Fixed,
    /// GKrellM: zero baseline, grid resolution snapped to a 1-2-3-5-7 table,
    /// five-grid base, sticky base with recalibration.
    GridSnap,
    /// krellix: zero baseline, ceiling follows the current sample upward with
    /// 10% headroom and decays 1% per sample, with a 1 KiB/s floor.
    AdaptivePeak,
};

struct ChartScale {
    ChartScaleMode mode = ChartScaleMode::Legacy;
    /// Optional cap on the top of the scale, in the graph's own units (percent
    /// or KiB/s). <= 0 means none. Ignored in `Legacy` mode.
    double ceiling = 0.0;
    /// GKrellM "Number of Grids": 0 = auto, 1..5 = fixed grid divisions.
    /// Ignored in `Legacy` mode.
    int fixedGrids = 0;

    bool operator==(const ChartScale &) const = default;
};

ChartKind chartKindFor(std::string_view panelKind);

/// Source-app rule for `kind` under `profile`. `Current` and any kind without a
/// rule resolve to `Legacy`.
ChartScaleMode scaleModeFor(ScaleProfile profile, ChartKind kind);

/// Precedence: the panel's `graph_scale`, then the theme's `[graph]
/// scale_profile` when `[bar] follow_theme_charts` is true, then nothing.
std::optional<ScaleProfile> effectiveScaleProfile(const PanelConfig &panel, const BarConfig &bar,
                                                  const Theme &theme);

/// The full per-panel decision. Returns `Legacy` (and a zero ceiling) unless a
/// profile applies, so an unset configuration never alters a chart.
ChartScale resolveChartScale(const PanelConfig &panel, const BarConfig &bar, const Theme &theme);

// ---- GKrellM grid snapping (src/chart.c) ------------------------------------

struct GridScaleConfig {
    /// Grid resolution before the first auto-rescale (the monitor's default).
    double initialRes = 1.0;
    /// Grid resolution limits, already members of the sequence table.
    double minRes = 1.0;
    double maxRes = 500000000.0;
    /// false: 1-2-3-5-7 table (GKrellM's default); true: 1-2-5 table.
    bool sequence125 = false;
    /// GKrellM's "auto resolution stick": never recalibrate downward.
    bool stick = false;
    /// GKrellM's "Number of Grids": 0 = auto, 1..5 = fixed divisions.
    int fixedGrids = 0;
};

struct GridScaleState {
    double base = 0.0;      // maxval_auto_base
    double peak = 0.0;      // maxval_peak
    double maxvalAuto = 0.0;
    double res = 0.0;       // current grid resolution
    int recalDelay = 0;     // auto_recalibrate_delay
    bool primed = false;
};

struct GridScaleResult {
    double max = 0.0; ///< scale_max, a multiple of `res`
    double res = 0.0; ///< grid resolution (distance between grid lines)
};

/// `gkrellm_125_sequence(value, use125, low, high, snap_to_table=TRUE, roundup)`.
double gridSequence(double value, bool sequence125, double low, double high, bool roundUp);

/// One `setup_chart_scalemax()` step, fed the maximum of the values currently
/// on the chart in the monitor's native unit (bytes/s). With `fixedGrids > 0`
/// the resolution is chosen from maxval/N and the top is exactly N grids;
/// otherwise the auto-grid rules apply. The `previous_total` cap does not apply
/// to net/disk, which store no total.
GridScaleResult updateGridScale(GridScaleState &state, double maxval,
                                const GridScaleConfig &config);

/// Grid resolution defaults and limits per monitor (net.c / disk.c).
GridScaleConfig gridScaleConfigFor(ChartKind kind);

/// Native units (bytes) per graph value: net/disk graphs carry KiB/s.
double chartUnitFor(ChartKind kind);

// ---- krellix adaptive peak (NetMonitor.cpp / DiskMonitor.cpp) ---------------

inline constexpr double kAdaptiveFloorBytes = 1024.0; // 1 KB/s
inline constexpr double kAdaptiveDecay = 0.99;
inline constexpr double kAdaptiveGrow = 1.10;

struct AdaptivePeakState {
    double max = 0.0;
};

/// `max = max(floor, max * decay, sample * grow)`; returns the new ceiling.
double updateAdaptivePeak(AdaptivePeakState &state, double sample,
                          double floorValue = kAdaptiveFloorBytes);

} // namespace xerotop
