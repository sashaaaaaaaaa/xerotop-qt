#include "style.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <sstream>

#include <QColor>
#include <QStyle>
#include <QVariant>
#include <QWidget>

#include "widgets/meter_widgets.h"

namespace xerotop {
namespace {

std::string rgba(std::string_view hex, double alpha) {
    const auto [r, g, b] = parseHex(hex);
    const int a = static_cast<int>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0));
    std::ostringstream out;
    out << "rgba(" << r << ',' << g << ',' << b << ',' << a << ')';
    return out.str();
}

int clampFont(int value) { return std::clamp(value, 4, 96); }

QString alertPropertyName(AlertLevel level) {
    switch (level) {
    case AlertLevel::Warning: return QStringLiteral("warn");
    case AlertLevel::Alarm: return QStringLiteral("alarm");
    case AlertLevel::None: return {};
    }
    return {};
}

Rgba rgbaFromQColor(const QColor &color) {
    return {color.redF(), color.greenF(), color.blueF(), color.alphaF()};
}

std::optional<Rgba> roleColor(const QString &role, const Theme &theme) {
    const Palette palette = theme.palette();
    if (role == QLatin1String("green"))
        return palette.green;
    if (role == QLatin1String("cyan"))
        return palette.cyan;
    if (role == QLatin1String("amber"))
        return palette.amber;
    if (role == QLatin1String("red"))
        return palette.red;
    if (role == QLatin1String("violet"))
        return palette.violet;
    return std::nullopt;
}

} // namespace

Rgba alertColor(AlertLevel level, const Theme &theme) {
    const Palette palette = theme.palette();
    switch (level) {
    case AlertLevel::Warning: return palette.amber;
    case AlertLevel::Alarm: return palette.red;
    case AlertLevel::None: break;
    }
    return {};
}

AlertLevel alertState(const QWidget *widget) {
    if (!widget)
        return AlertLevel::None;
    const QString state = widget->property("alert").toString();
    if (state == QLatin1String("warn"))
        return AlertLevel::Warning;
    if (state == QLatin1String("alarm"))
        return AlertLevel::Alarm;
    return AlertLevel::None;
}

void applyAlertState(QWidget *widget, AlertLevel level) {
    if (!widget)
        return;
    const QString next = alertPropertyName(level);
    if (widget->property("alert").toString() == next)
        return;
    widget->setProperty("alert", next.isEmpty() ? QVariant() : QVariant(next));
    if (QStyle *style = widget->style()) {
        style->unpolish(widget);
        style->polish(widget);
    }
    widget->update();
}

void applyMeterAlert(BarMeter *meter, AlertLevel level, const Theme &theme) {
    if (!meter)
        return;
    applyAlertState(meter, level);
    if (level != AlertLevel::None) {
        meter->setColor(alertColor(level, theme));
        return;
    }
    const QColor base = meter->property("alertBaseColor").value<QColor>();
    std::optional<Rgba> baseColor;
    if (base.isValid())
        baseColor = rgbaFromQColor(base);
    else
        baseColor = roleColor(meter->property("colorRole").toString(), theme);

    if (baseColor)
        meter->setColor(*baseColor);

    // setColor() resets the indicator to the base/role colour; restore an
    // explicit theme indicator override outside alert states. Alert colours
    // intentionally win while active.
    if (!theme.meter.indicator.empty()) {
        const double alpha = baseColor ? baseColor->a : 1.0;
        meter->setIndicatorColor(rgbaFromHex(theme.meter.indicator, alpha));
    }
}

BarCorners barCorners(const BarConfig &bar) {
    const int radius = std::max(0, bar.cornerRadius);
    if (radius == 0)
        return {};
    switch (bar.cornerMode) {
    case CornerMode::Uniform:
        return {radius, radius, radius, radius};
    case CornerMode::OppositeEdges:
        switch (bar.edge) {
        case Edge::Left: return {0, radius, 0, radius};
        case Edge::Right: return {radius, 0, radius, 0};
        case Edge::Top: return {0, 0, radius, radius};
        case Edge::Bottom: return {radius, radius, 0, 0};
        }
        break;
    case CornerMode::EdgeAware: {
        // A corner rounds only when it touches no screen edge: neither the
        // docked edge nor a perpendicular end that reaches one. This mirrors
        // Theme::css() in the Rust common crate.
        bool dockedTopLeft = false;
        bool dockedTopRight = false;
        bool dockedBottomLeft = false;
        bool dockedBottomRight = false;
        switch (bar.edge) {
        case Edge::Right: dockedTopRight = dockedBottomRight = true; break;
        case Edge::Left: dockedTopLeft = dockedBottomLeft = true; break;
        case Edge::Top: dockedTopLeft = dockedTopRight = true; break;
        case Edge::Bottom: dockedBottomLeft = dockedBottomRight = true; break;
        }

        const bool lengthFull = bar.length.full;
        bool startTouches = true;
        bool endTouches = true;
        if (!lengthFull) {
            switch (bar.align) {
            case Align::Start: startTouches = true; endTouches = false; break;
            case Align::End: startTouches = false; endTouches = true; break;
            case Align::Center: startTouches = false; endTouches = false; break;
            }
        }

        const bool vertical = bar.edge == Edge::Left || bar.edge == Edge::Right;
        bool perpTopLeft = startTouches;
        bool perpTopRight = startTouches;
        bool perpBottomLeft = endTouches;
        bool perpBottomRight = endTouches;
        if (!vertical) {
            perpTopRight = endTouches;
            perpBottomLeft = startTouches;
            perpBottomRight = endTouches;
        }

        const auto round = [radius](bool touches) { return touches ? 0 : radius; };
        return {
            round(dockedTopLeft || perpTopLeft),
            round(dockedTopRight || perpTopRight),
            round(dockedBottomLeft || perpBottomLeft),
            round(dockedBottomRight || perpBottomRight),
        };
    }
    }
    return {};
}

QColor barBackground(const Theme &theme, const Config &config) {
    const auto [r, g, b] = parseHex(theme.background);
    QColor color(r, g, b);
    color.setAlphaF(std::clamp(config.bar.opacity, 0.0, 1.0));
    return color;
}

QFont barFont(const Theme &theme, const Config &config) {
    QFont font(QString::fromStdString(sanitizeFont(theme.fontFamily)));
    font.setStyleHint(QFont::Monospace);
    font.setFixedPitch(true);
    const int size = config.font.normal ? *config.font.normal : theme.fontNormal;
    font.setPixelSize(clampFont(size));
    return font;
}

QString buildStylesheet(const Theme &theme, const Config &config) {
    Theme effective = theme;
    if (config.font.small)
        effective.fontSmall = *config.font.small;
    if (config.font.normal)
        effective.fontNormal = *config.font.normal;
    if (config.font.large)
        effective.fontLarge = *config.font.large;

    const std::string font = sanitizeFont(effective.fontFamily);
    const std::string label = normalizeHex(effective.label);
    const std::string value = normalizeHex(effective.foreground);
    const std::string muted = normalizeHex(effective.muted);
    const std::string clockColor =
        effective.clock.empty() ? label : normalizeHex(effective.clock);
    // On-chart readings keep the original role's font size and only override
    // the colour. The empty fallbacks preserve xerotop's historical look.
    const std::string chartText =
        effective.chartText.empty() ? muted : normalizeHex(effective.chartText);
    const std::string chartTextAlt =
        effective.chartTextAlt.empty() ? chartText : normalizeHex(effective.chartTextAlt);
    const std::string icon = lightenHex(effective.label, 0.12);
    const std::string bright = lightenHex(effective.foreground, 0.3);
    const std::string background = normalizeHex(effective.background);
    // Krellix bolds values and leaves labels normal; the defaults here keep the
    // historical opposite so existing themes are unchanged.
    const std::string labelWeight = effective.labelBold ? "    font-weight: bold;\n" : "";
    const std::string valueWeight = effective.valueBold ? "    font-weight: bold;\n" : "";

    std::ostringstream css;
    // The root fill is painted by BarWindow::paintEvent (rounded path), not by
    // QSS: a top-level translucent widget does not reliably paint a stylesheet
    // background, and the rounded path gives us the corner shape directly.
    css << "QWidget[role=\"panel\"] {\n"
        << "    background: transparent;\n"
        << "}\n"
        << "QLabel[role=\"label\"] {\n"
        << "    font-family: \"" << font << "\", monospace;\n"
        << "    font-size: " << clampFont(effective.fontNormal) << "px;\n"
        << labelWeight
        << "    color: " << label << ";\n"
        << "}\n"
        << "QLabel[role=\"value\"] {\n"
        << "    font-family: \"" << font << "\", monospace;\n"
        << "    font-size: " << clampFont(effective.fontNormal) << "px;\n"
        << valueWeight
        << "    color: " << value << ";\n"
        << "}\n"
        << "QLabel[role=\"sub\"] {\n"
        << "    font-size: " << clampFont(effective.fontSmall) << "px;\n"
        << "    color: " << muted << ";\n"
        << "}\n"
        << "QLabel[fs=\"s\"] { font-size: " << clampFont(effective.fontSmall) << "px; }\n"
        << "QLabel[fs=\"m\"] { font-size: " << clampFont(effective.fontNormal) << "px; }\n"
        << "QLabel[fs=\"l\"] { font-size: " << clampFont(effective.fontLarge) << "px; }\n"
        << "QLabel[fc=\"muted\"] { color: " << muted << "; }\n"
        << "QLabel[fc=\"label\"] { color: " << label << "; }\n"
        << "QLabel[fc=\"value\"] { color: " << value << "; }\n"
        << "QLabel[role=\"clock-time\"] {\n"
        << "    font-family: \"" << font << "\", monospace;\n"
        << (effective.clockBold ? "    font-weight: bold;\n" : "")
        << "    font-size: " << clampFont(effective.fontLarge) << "px;\n"
        << "    color: " << clockColor << ";\n"
        << "}\n"
        << "QLabel[role=\"clock-ampm\"] {\n"
        << "    font-size: " << clampFont(effective.fontSmall) << "px;\n"
        << "    color: " << value << ";\n"
        << "}\n"
        << "QLabel[role=\"clock-date\"] {\n"
        << "    font-size: " << clampFont(effective.fontSmall) << "px;\n"
        << "    color: " << value << ";\n"
        << "}\n"
        << "QLabel[role=\"clock-daynum\"] {\n"
        << "    font-weight: bold;\n"
        << "    font-size: " << clampFont(effective.fontNormal) << "px;\n"
        << "    color: " << label << ";\n"
        << "}\n"
        << "QLabel[chart-text=\"normal\"] { color: " << chartText << "; }\n"
        << "QLabel[chart-text=\"alt\"] { color: " << chartTextAlt << "; }\n"
        << "QToolButton[role=\"hbtn\"] {\n"
        << "    background: transparent;\n"
        << "    border: none;\n"
        << "    padding: 0 4px;\n"
        << "    color: " << label << ";\n"
        << "    font-size: 17px;\n"
        << "}\n"
        << "QToolButton[role=\"hbtn\"]:hover { color: " << bright << "; }\n"
        << "QWidget[role=\"graph\"] {\n"
        << "    background-color: "
        << rgba(effective.graphBackground, effective.graphBackgroundOpacity) << ";\n"
        << "}\n"
        << "QLabel[role=\"meter-icon\"] {\n"
        << "    color: " << icon << ";\n"
        << "    font-size: 20px;\n"
        << "}\n"
        << "QLabel[role=\"mail-icon\"] {\n"
        << "    color: " << icon << ";\n"
        << "    font-size: 20px;\n"
        << "}\n"
        << "QLabel[role=\"weather-icon\"] {\n"
        << "    color: " << icon << ";\n"
        << "    font-size: 26px;\n"
        << "}\n"
        << "QToolButton[role=\"task\"] {\n"
        << "    background: transparent;\n"
        << "    border: none;\n"
        << "    padding: 1px 3px;\n"
        << "    color: " << label << ";\n"
        << "    font-size: " << clampFont(effective.fontSmall) << "px;\n"
        << "}\n"
        << "QToolButton[role=\"task\"]:hover { color: " << value << "; }\n"
        << "QToolButton[role=\"task\"][taskActive=\"true\"] {\n"
        << "    background-color: rgba(255,255,255,0.10);\n"
        << "    color: " << bright << ";\n"
        << "    border-radius: 4px;\n"
        << "}\n"
        << "QToolButton[role=\"task\"][taskMin=\"true\"] {\n"
        << "    color: " << muted << ";\n"
        << "    font-style: italic;\n"
        << "    background-color: rgba(255,255,255,0.03);\n"
        << "    border-radius: 4px;\n"
        << "}\n"
        << "QToolButton[role=\"tray-item\"] {\n"
        << "    background: transparent;\n"
        << "    border: none;\n"
        << "    padding: 2px;\n"
        << "}\n"
        << "QToolButton[role=\"tray-item\"]:hover {\n"
        << "    background-color: rgba(255,255,255,0.10);\n"
        << "}\n"
        << "QMenu[role=\"ctx-menu\"] {\n"
        << "    background-color: " << background << ";\n"
        << "    color: " << value << ";\n"
        << "    border: 1px solid " << muted << ";\n"
        << "    padding: 4px;\n"
        << "}\n"
        << "QMenu[role=\"ctx-menu\"]::item {\n"
        << "    background: transparent;\n"
        << "    padding: 4px 14px;\n"
        << "}\n"
        << "QMenu[role=\"ctx-menu\"]::item:selected {\n"
        << "    background-color: rgba(255,255,255,0.10);\n"
        << "    color: " << bright << ";\n"
        << "}\n"
        << "QMenu[role=\"ctx-menu\"]::separator {\n"
        << "    height: 1px;\n"
        << "    background: " << muted << ";\n"
        << "    margin: 4px 8px;\n"
        << "}\n";
    if (!effective.textMeterBg.empty()) {
        css << "QWidget[role=\"text-meter\"] {\n"
            << "    background-color: "
            << rgba(effective.textMeterBg, effective.textMeterBgOpacity) << ";\n"
            << "    border-radius: 2px;\n"
            << "}\n";
    }
    // Alert rules come last so a threshold wins over the label's ordinary
    // colour and over a chart-text role on an overlay reading.
    css << "QLabel[alert=\"warn\"] { color: " << normalizeHex(effective.amber) << "; }\n"
        << "QLabel[alert=\"alarm\"] { color: " << normalizeHex(effective.red) << "; }\n";
    return QString::fromStdString(css.str());
}

} // namespace xerotop
