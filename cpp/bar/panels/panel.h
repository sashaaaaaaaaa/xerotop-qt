// A panel: its widget, its base update interval, and the callback the central
// scheduler invokes when the panel is due. Builders live in panels/.

#pragma once

#include <cstddef>
#include <functional>
#include <optional>

#include <QWidget>

#include "config.h"
#include "theme.h"

namespace xerotop {

class TaskbarHost;
class TrayHost;
class ThemeAssets;

struct Panel {
    QWidget *widget = nullptr;
    double interval = 1.0;
    /// Index into Config::panel, so live option edits reach the right panel.
    std::size_t configIndex = 0;
    std::function<void()> update;
    /// Toggle per-frame graph scrolling in place (AC<->battery transitions).
    std::function<void(bool)> setSmooth;
    /// Move secondary text in or out of the graph without rebuilding the panel.
    std::function<void(bool)> setTextOverlay;
    /// Place an overlaid reading in a corner without rebuilding the panel.
    std::function<void(OverlayTextCorner)> setTextOverlayCorner;
    /// Switch net RX/TX indicators between image/hidden/painted modes in place.
    std::function<void(NetLedMode)> setNetLedMode;
    /// Show or hide the CPU usage bar without rebuilding the panel.
    std::function<void(bool)> setBarVisible;
    /// Retune the optional GKrellM-style CPU bar timer/EMA in place.
    std::function<void(const PanelConfig &)> refreshBarCadence;
    /// Retune the central scheduler interval in place. Returning nullopt keeps
    /// the panel off the scheduler cadence (mail/weather/tray/listener panels).
    std::function<std::optional<double>(const PanelConfig &)> refreshInterval;
    /// Refresh panel-local config used by the update callback (text format,
    /// thresholds, ...). Applied on the restyle tier so edits take effect
    /// without rebuilding the panel or dropping graph history.
    std::function<void(const PanelConfig &)> refreshConfig;
    /// Re-measure width-dependent rows after a font/theme or bar-thickness edit.
    /// Called from the light apply tiers so width-aware panels adapt without a
    /// rebuild (which would drop graph history). Must be idempotent.
    std::function<void()> relayout;
    /// Re-read the live mail config after a `mail`-tier change (no rebuild).
    std::function<void()> mailConfigChanged;
};

struct PanelContext {
    const Config &config;
    const Theme &theme;
    bool horizontal = false;
    bool smooth = true;
    /// Resolve the controller's current config at call time. Header buttons use
    /// this so command-only edits apply live (the `header` tier).
    std::function<const Config &()> currentConfig;
    /// Process-lifetime platform hosts, created by BarWindow on first use. They
    /// survive panel rebuilds so the Wayland listener and D-Bus watcher are
    /// spawned exactly once.
    TaskbarHost *taskbar = nullptr;
    TrayHost *tray = nullptr;
    /// Theme-pack image surfaces; null for tests and flat themes.
    ThemeAssets *assets = nullptr;
    /// Kind currently being built (header, cpu, memory, ...).
    std::string panelKind{};
};

/// Build a panel from its config, or nullopt for an unknown type. Header/clock,
/// metric panels, mail/weather and the taskbar/tray are implemented; other
/// kinds fall back to a placeholder.
std::optional<Panel> buildPanel(const PanelConfig &config, const PanelContext &context);

} // namespace xerotop
