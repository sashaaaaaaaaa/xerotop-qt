// QSS generation and background painting for the bar surface. The theme
// palette is shared with the common library; this file only maps it onto Qt
// style rules and the rounded background path.

#pragma once

#include <QColor>
#include <QFont>
#include <QString>

#include "alerts.h"
#include "config.h"
#include "theme.h"

class QWidget;

namespace xerotop {

class BarMeter;

/// Per-corner radii after applying the edge/align/length rules.
struct BarCorners {
    int topLeft = 0;
    int topRight = 0;
    int bottomLeft = 0;
    int bottomRight = 0;
};

BarCorners barCorners(const BarConfig &bar);

/// The bar fill (theme background at the configured opacity).
QColor barBackground(const Theme &theme, const Config &config);

/// The effective font (config overrides win over theme defaults).
QFont barFont(const Theme &theme, const Config &config);

/// The stylesheet applied to the bar window only (not the prefs window).
QString buildStylesheet(const Theme &theme, const Config &config);

/// Warning uses the theme's amber, alarm its red. `None` is intentionally
/// unset: a panel with no thresholds keeps the palette it had before.
Rgba alertColor(AlertLevel level, const Theme &theme);

/// Read/write the dynamic `alert` widget property. Changing it repolishes the
/// widget so the QSS colour rule takes effect without a rebuild.
AlertLevel alertState(const QWidget *widget);
void applyAlertState(QWidget *widget, AlertLevel level);

/// Recolour a level meter for an alert. With `None` the meter returns to its
/// `alertBaseColor` (explicit sensor colour) or its `colorRole` palette entry;
/// a theme restyle re-applies the same rule without losing graph history.
void applyMeterAlert(BarMeter *meter, AlertLevel level, const Theme &theme);

} // namespace xerotop
