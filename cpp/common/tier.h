// Live-apply tier classification. `full` is the default for any difference not
// explicitly narrowed, so a config field added later can never silently leave
// the bar stale.

#pragma once

#include <string>
#include <utility>

#include "config.h"
#include "theme.h"

namespace xerotop {

struct Needs {
    bool restyle = false;
    bool relayout = false;
    bool mail = false;
    bool header = false;
    bool smooth = false;
    /// CPU bar cadence/EMA settings changed; retune the panel's fast bar timer
    /// without rebuilding panels or dropping graph history.
    bool barCadence = false;
    /// Base panel intervals changed; retune the scheduler in place rather than
    /// rebuilding panels and dropping graph history.
    bool panelIntervals = false;
    bool themeSync = false;
    bool full = false;

    bool empty() const { return *this == Needs{}; }
    bool operator==(const Needs &) const = default;
};

/// Resolve `name`, stamp any bundled panel colors into `cfg`, and classify the
/// switch.
std::pair<Theme, Needs> selectTheme(Config &cfg, const Theme &current, std::string_view name);

Needs needs(const Config &oldConfig, const Theme &oldTheme, const Config &newConfig,
            const Theme &newTheme);

} // namespace xerotop
