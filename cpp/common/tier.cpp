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

/// A panel edit that only moves secondary text in or out of the graph, toggles
/// the CPU usage bar, or retunes the optional fast bar can be applied in place
/// without rebuilding the panel and dropping graph history.
bool panelInPlaceOnly(const std::vector<PanelConfig> &a,
                      const std::vector<PanelConfig> &b) {
    if (a.size() != b.size())
        return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        PanelConfig left = a[i];
        PanelConfig right = b[i];
        left.overlayText.reset();
        right.overlayText.reset();
        left.showBar.reset();
        right.showBar.reset();
        left.barInterval.reset();
        right.barInterval.reset();
        left.barEmaPeriod.reset();
        right.barEmaPeriod.reset();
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

std::vector<PanelConfig> withoutCadence(std::vector<PanelConfig> panels) {
    for (PanelConfig &panel : panels) {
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

    if (oldConfig.bar.opacity != newConfig.bar.opacity ||
        oldConfig.bar.cornerRadius != newConfig.bar.cornerRadius ||
        oldConfig.bar.cornerMode != newConfig.bar.cornerMode)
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

    if (!(oldConfig.panel == newConfig.panel)) {
        if (panelInPlaceOnly(oldConfig.panel, newConfig.panel)) {
            // Only cadence changed? It has its own light-apply tier; otherwise
            // the in-place overlay/bar-visibility edit still needs a restyle.
            if (withoutCadence(oldConfig.panel) != withoutCadence(newConfig.panel))
                result.restyle = true;
        } else
            result.full = true;
    }

    return result;
}

} // namespace xerotop
