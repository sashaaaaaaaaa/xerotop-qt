#include "tier.h"

namespace xerotop {
namespace {

bool headerCommandsOnly(const std::vector<HeaderButton> &a,
                        const std::vector<HeaderButton> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].slot != b[i].slot || a[i].icon != b[i].icon || a[i].color != b[i].color ||
            a[i].command == b[i].command)
            return false;
    }
    return true;
}

bool enabled(const std::optional<bool> &value) { return value.value_or(false); }

/// Materialized defaults have the same runtime effect as an absent key. Importers
/// may write them as data, but they must not force a light-apply tier.
void normalizeCompatibilityFields(PanelConfig &panel, bool followThemeCharts) {
    if (panel.graphScale && *panel.graphScale == ScaleProfile::Current && !followThemeCharts)
        panel.graphScale.reset();
    if (panel.graphScaleMax && *panel.graphScaleMax <= 0.0)
        panel.graphScaleMax.reset();
    if (panel.graphFixedGrids && *panel.graphFixedGrids <= 0)
        panel.graphFixedGrids.reset();
    if (panel.cpuStack && !*panel.cpuStack)
        panel.cpuStack.reset();
    if (!enabled(panel.cpuStack))
        panel.omitNice.reset();
    if (panel.omitNice && !*panel.omitNice)
        panel.omitNice.reset();
}

/// Clear every field with a light apply path. `cpuStack` is deliberately left
/// alone: it changes the series count and must still force a full rebuild.
void clearInPlaceFields(PanelConfig &panel, bool followThemeCharts) {
    normalizeCompatibilityFields(panel, followThemeCharts);
    panel.interval = 0.0;
    panel.barInterval.reset();
    panel.barEmaPeriod.reset();
    panel.overlayText.reset();
    panel.overlayTextCorner.reset();
    panel.netLeds.reset();
    panel.showBar.reset();
    panel.graphScale.reset();
    panel.graphScaleMax.reset();
    panel.graphFixedGrids.reset();
    // omit_nice is light in-place only while cpu_stack is active (series count
    // unchanged); when cpu_stack is off it has no runtime effect and is kept out
    // of the in-place path by normalize, but leave it here for the active case.
    if (enabled(panel.cpuStack))
        panel.omitNice.reset();
    panel.textFormat.reset();
    panel.warnAbove.reset();
    panel.alarmAbove.reset();
    panel.warnBelow.reset();
    panel.alarmBelow.reset();
}

/// A panel edit that only changes a light-apply field can be applied in place
/// without rebuilding the panel and dropping graph history.
bool panelInPlaceOnly(const std::vector<PanelConfig> &a, const std::vector<PanelConfig> &b,
                      bool followThemeCharts) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        PanelConfig left = a[i];
        PanelConfig right = b[i];
        clearInPlaceFields(left, followThemeCharts);
        clearInPlaceFields(right, followThemeCharts);
        if (!(left == right))
            return false;
    }
    return true;
}

bool barCadenceChanged(const std::vector<PanelConfig> &a,
                       const std::vector<PanelConfig> &b) {
    if (a.size() != b.size())
        return false; // a structural change already forces a full rebuild
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].barInterval != b[i].barInterval || a[i].barEmaPeriod != b[i].barEmaPeriod)
            return true;
    }
    return false;
}

bool panelIntervalsChanged(const std::vector<PanelConfig> &a,
                           const std::vector<PanelConfig> &b) {
    if (a.size() != b.size())
        return false; // a structural change already forces a full rebuild
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (a[i].interval != b[i].interval)
            return true;
    }
    return false;
}

/// Drop fields with their own light tier so remaining differences identify the
/// restyle tier (overlay position/bar visibility and the new compat options).
std::vector<PanelConfig> withoutOwnTierFields(std::vector<PanelConfig> panels,
                                              bool followThemeCharts) {
    for (PanelConfig &panel : panels) {
        normalizeCompatibilityFields(panel, followThemeCharts);
        panel.interval = 0.0;
        panel.barInterval.reset();
        panel.barEmaPeriod.reset();
    }
    return panels;
}

} // namespace

std::pair<Theme, Needs> selectTheme(Config &cfg, const Theme &current, std::string_view name) {
    const Theme next = resolveTheme(name);
    Config newConfig = cfg;
    newConfig.theme = std::string(name);
    if (next.sensors)
        newConfig.temp.sensors = *next.sensors;
    if (next.header)
        newConfig.header = *next.header;
    const Needs classification = needs(cfg, current, newConfig, next);
    cfg = std::move(newConfig);
    return {next, classification};
}

Needs needs(const Config &oldConfig, const Theme &oldTheme, const Config &newConfig,
            const Theme &newTheme) {
    Needs result;
    if (oldConfig == newConfig && oldTheme == newTheme)
        return result;

    const bool graphChanged = oldTheme.green != newTheme.green ||
                              oldTheme.cyan != newTheme.cyan ||
                              oldTheme.amber != newTheme.amber ||
                              oldTheme.red != newTheme.red ||
                              oldTheme.violet != newTheme.violet;
    const bool bundleChanged = oldTheme.sensors != newTheme.sensors ||
                               oldTheme.header != newTheme.header;
    if (bundleChanged) {
        // Bundled panel config is merged into the live config; rebuild so the
        // structural/header/sensor changes take effect.
        result.full = true;
    } else if (graphChanged) {
        // Palette colors are pushed into existing graphs/meters in place.
        result.restyle = true;
    } else if (!(oldTheme == newTheme)) {
        result.restyle = true;
    }

    if (!(oldConfig.font == newConfig.font))
        result.restyle = true;

    // Shared graph geometry changes affect every panel that inherits a value.
    // Rebuild those graphs so their dimensions and history windows are applied.
    if (!(oldConfig.graphDefaults == newConfig.graphDefaults))
        result.full = true;

    if (oldConfig.bar.opacity != newConfig.bar.opacity ||
        oldConfig.bar.cornerRadius != newConfig.bar.cornerRadius ||
        oldConfig.bar.cornerMode != newConfig.bar.cornerMode ||
        enabled(oldConfig.bar.followThemeCharts) != enabled(newConfig.bar.followThemeCharts))
        result.restyle = true;

    if (oldConfig.bar.thickness != newConfig.bar.thickness ||
        oldConfig.bar.monitor != newConfig.bar.monitor ||
        oldConfig.bar.layer != newConfig.bar.layer ||
        oldConfig.bar.floating != newConfig.bar.floating ||
        oldConfig.bar.x != newConfig.bar.x || oldConfig.bar.y != newConfig.bar.y)
        result.relayout = true;

    if (!(oldConfig.bar.length == newConfig.bar.length) ||
        oldConfig.bar.align != newConfig.bar.align) {
        result.relayout = true;
        result.restyle = true;
    }

    if (oldConfig.bar.smooth != newConfig.bar.smooth ||
        oldConfig.bar.smoothBattery != newConfig.bar.smoothBattery)
        result.smooth = true;

    if (!(oldConfig.mail == newConfig.mail))
        result.mail = true;

    if (!(oldConfig.themeSwitch == newConfig.themeSwitch))
        result.themeSync = true;

    if (!(oldConfig.header == newConfig.header)) {
        if (headerCommandsOnly(oldConfig.header, newConfig.header))
            result.header = true;
        else
            result.full = true;
    }

    if (oldConfig.bar.edge != newConfig.bar.edge ||
        oldConfig.bar.reverse != newConfig.bar.reverse ||
        oldConfig.bar.graphGamma != newConfig.bar.graphGamma ||
        oldConfig.bar.meterThickness != newConfig.bar.meterThickness ||
        !(oldConfig.power == newConfig.power) || !(oldConfig.tray == newConfig.tray) ||
        !(oldConfig.temp == newConfig.temp) || !(oldConfig.weather == newConfig.weather) ||
        !(oldConfig.actions == newConfig.actions))
        result.full = true;

    if (barCadenceChanged(oldConfig.panel, newConfig.panel))
        result.barCadence = true;

    if (panelIntervalsChanged(oldConfig.panel, newConfig.panel))
        result.panelIntervals = true;

    if (!(oldConfig.panel == newConfig.panel)) {
        const bool followThemeCharts = enabled(newConfig.bar.followThemeCharts);
        if (panelInPlaceOnly(oldConfig.panel, newConfig.panel, followThemeCharts)) {
            // Interval/bar-cadence edits have their own light tiers; remaining
            // in-place changes still need a restyle.
            if (withoutOwnTierFields(oldConfig.panel, followThemeCharts) !=
                withoutOwnTierFields(newConfig.panel, followThemeCharts))
                result.restyle = true;
        } else
            result.full = true;
    }

    return result;
}

} // namespace xerotop
