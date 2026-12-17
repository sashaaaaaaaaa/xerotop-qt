// Optional alert thresholds shared by config parsing, prefs and the bar.
// Unset thresholds keep the bar in its historical, check-free state.

#pragma once

#include "config.h"

namespace xerotop {

enum class AlertLevel { None, Warning, Alarm };

/// Evaluate a reading in the panel's own units (percent, degrees, bytes/s, ...)
/// against the four optional thresholds. Alarm wins over warning; high checks
/// fire at or above their limit and low checks at or below theirs. A config
/// with no thresholds always returns `None`, so no panel pays for a check
/// unless the user opted in.
AlertLevel evaluateAlert(double value, const PanelConfig &config);

} // namespace xerotop
