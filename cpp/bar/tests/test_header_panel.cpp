// Header clock tests: AM/PM formatting, baseline alignment and the panel
// label/value font sizing. Builds the panels offscreen, so no compositor is
// required.

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iostream>
#include <string>

#include <QApplication>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QToolButton>
#include <QWidget>

#include "config.h"
#include "panels/header_panel.h"
#include "style.h"
#include "theme.h"

namespace {

int failures = 0;

void check(bool condition, const std::string &what) {
    if (!condition) {
        std::cerr << "FAIL: " << what << '\n';
        ++failures;
    }
}

QLabel *labelWithRole(QWidget *root, const char *role) {
    for (QLabel *label : root->findChildren<QLabel *>()) {
        if (label->property("role").toString() == QLatin1String(role))
            return label;
    }
    return nullptr;
}

int centerDoubledIn(QWidget *root, QWidget *widget) {
    return 2 * widget->mapTo(root, QPoint(0, 0)).y() + widget->height();
}

/// Bounding box of the non-transparent pixels a widget paints.
QRect inkBounds(QWidget *widget) {
    QImage image(widget->size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    widget->render(&image);
    int left = image.width();
    int right = -1;
    int top = image.height();
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (image.pixelColor(x, y).alpha() <= 8)
                continue;
            left = std::min(left, x);
            right = std::max(right, x);
            top = std::min(top, y);
            bottom = std::max(bottom, y);
        }
    }
    return right < left ? QRect() : QRect(left, top, right - left + 1, bottom - top + 1);
}

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    xerotop::Config config = xerotop::defaultConfig();
    config.header.clear();
    config.panel.clear();
    xerotop::PanelConfig panelConfig;
    panelConfig.kind = "header";
    panelConfig.timeFormat = "%I:%M %p";
    panelConfig.dateFormat = "%a %d %b";
    config.panel.push_back(panelConfig);

    const xerotop::Theme theme = xerotop::defaultTheme();
    xerotop::PanelContext context{
        config, theme, false, true,
        [&config]() -> const xerotop::Config & { return config; }, nullptr, nullptr};
    auto panel = xerotop::buildHeaderPanel(panelConfig, context);
    check(panel.has_value(), "header panel builds");
    if (!panel)
        return EXIT_FAILURE;

    panel->update();
    QWidget *root = panel->widget;
    root->setStyleSheet(xerotop::buildStylesheet(theme, config));
    root->show();
    QApplication::processEvents();

    QLabel *time = labelWithRole(root, "clock-time");
    QLabel *ampm = labelWithRole(root, "clock-ampm");
    check(time != nullptr, "clock time label exists");
    check(ampm != nullptr, "clock am/pm label exists");
    if (!time || !ampm)
        return EXIT_FAILURE;

    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_r(&now, &local);
    const QString expected = local.tm_hour < 12 ? QStringLiteral("AM") : QStringLiteral("PM");
    check(ampm->text() == expected, "clock renders an uppercase AM/PM suffix");
    check(!time->text().contains(QLatin1Char(' ')),
          "clock splits the suffix out of the time label");

    check(std::abs(centerDoubledIn(root, time) - centerDoubledIn(root, ampm)) <= 1,
          "AM/PM is vertically centred on the clock text");
    check(ampm->fontMetrics().height() < time->fontMetrics().height(),
          "AM/PM keeps the smaller suffix font");

    // The bar is only as wide as its thickness, so the centred clock and the
    // edge-aligned header buttons share a narrow row. QToolButton's style adds
    // enough padding that the glyphs end up nearly touching the clock text;
    // keep a visible gap around the clock like the GTK bar.
    {
        root->resize(136, 120);
        QApplication::processEvents();
        QWidget *timeWidget = time->parentWidget();
        const QPoint timePos = timeWidget->mapTo(root, QPoint(0, 0));
        QList<QToolButton *> buttons;
        for (QToolButton *button : root->findChildren<QToolButton *>()) {
            if (button->property("role").toString() == QLatin1String("hbtn"))
                buttons.push_back(button);
        }
        check(buttons.size() == 2, "header builds the power and lock buttons");
        for (QToolButton *button : buttons) {
            const QPoint pos = button->mapTo(root, QPoint(0, 0));
            if (pos.x() < timePos.x()) {
                check(pos.x() + button->width() + 2 <= timePos.x(),
                      "power button clears the clock text");
            } else {
                check(pos.x() >= timePos.x() + timeWidget->width() + 2,
                      "lock button clears the clock text");
            }
        }
    }

    // QSS text rules must carry the theme's font size. Setting only the family
    // leaves qlabels at Qt's default 10 pt, silently ignoring `[font] normal`
    // and making every panel row taller than the GTK bar.
    {
        xerotop::PanelConfig cpuConfig;
        cpuConfig.kind = "cpu";
        auto cpu = xerotop::buildPanel(cpuConfig, context);
        check(cpu.has_value(), "cpu panel builds");
        if (cpu) {
            cpu->update();
            QWidget *cpuRoot = cpu->widget;
            cpuRoot->setStyleSheet(xerotop::buildStylesheet(theme, config));
            cpuRoot->show();
            QApplication::processEvents();
            QLabel *name = labelWithRole(cpuRoot, "label");
            QLabel *value = labelWithRole(cpuRoot, "value");
            check(name && name->font().pixelSize() == theme.fontNormal,
                  "panel labels use the theme's normal font size");
            check(value && value->font().pixelSize() == theme.fontNormal,
                  "panel values use the theme's normal font size");
        }
    }

    // Adaptive narrow header: at 100 px thickness the clock and the action
    // buttons cannot share one row. The header collapses to a right-side
    // gutter (actions one per row) instead of adding a third row. Below that,
    // the actions get their own row.
    {
        QWidget *area = root->findChild<QWidget *>(QStringLiteral("headerArea"));
        check(area != nullptr, "header area exists");
        QWidget *dateHost = nullptr;
        if (QLabel *dateLabel = labelWithRole(root, "clock-date"))
            dateHost = dateLabel->parentWidget();
        check(dateHost != nullptr, "clock date host exists");
        if (!area || !dateHost)
            return EXIT_FAILURE;

        QList<QToolButton *> buttons;
        for (QToolButton *button : root->findChildren<QToolButton *>()) {
            if (button->property("role").toString() == QLatin1String("hbtn"))
                buttons.push_back(button);
        }
        check(buttons.size() == 2, "narrow header keeps both action buttons");

        const auto setThickness = [&](int thickness) {
            // The bar's root margins are 6 px on each side, so the panel widget
            // is 12 px narrower than the configured thickness.
            root->resize(std::max(1, thickness - 12), 300);
            QApplication::processEvents();
        };
        const auto mode = [&] { return area->property("headerMode").toString(); };
        const auto clockPx = [&] { return area->property("clockPx").toInt(); };

        const auto checkLayout = [&](int thickness) {
            const QPoint timePos = time->parentWidget()->mapTo(area, QPoint(0, 0));
            const QRect timeRect(timePos, time->parentWidget()->size());
            const QPoint datePos = dateHost->mapTo(area, QPoint(0, 0));
            const QRect dateRect(datePos, dateHost->size());
            for (QToolButton *button : buttons) {
                const QRect rect(button->mapTo(area, QPoint(0, 0)), button->size());
                check(!rect.intersects(timeRect),
                      "header button clears the clock at " + std::to_string(thickness) + " px");
                check(!rect.intersects(dateRect),
                      "header button clears the date at " + std::to_string(thickness) + " px");
                check(rect.left() >= 0 && rect.right() < area->width(),
                      "header button stays inside the bar at " + std::to_string(thickness) +
                          " px");
            }
        };

        // The gutter shrinks the button padding so the clock can stay on two
        // rows. The stylesheet padding has to shrink with it: if the contents
        // rect ends up narrower than the glyph, Qt draws the text off-centre
        // and clips it. Render each button and compare its ink with the same
        // glyph drawn at a comfortable width.
        const auto checkGlyphInk = [&](int thickness) {
            for (QToolButton *button : buttons) {
                const QRect tight = inkBounds(button);
                const QSize original = button->size();
                button->resize(original.width() + 32, original.height());
                QApplication::processEvents();
                const QRect generous = inkBounds(button);
                button->resize(original);
                QApplication::processEvents();
                check(tight.width() > 0,
                      "header glyph renders at " + std::to_string(thickness) + " px");
                check(generous.width() > 0,
                      "header glyph has a visible size at " + std::to_string(thickness) + " px");
                check(tight.width() + 1 >= generous.width(),
                      "header glyph is not clipped at " + std::to_string(thickness) + " px");
            }
        };

        setThickness(136);
        check(mode() == QLatin1String("inline") || mode() == QLatin1String("gutter"),
              "wide header uses the inline row or the gutter");
        check(clockPx() == theme.fontLarge, "wide header keeps the full clock size");
        checkLayout(136);
        checkGlyphInk(136);

        setThickness(120);
        checkLayout(120);
        checkGlyphInk(120);

        setThickness(100);
        check(mode() == QLatin1String("gutter"), "100 px header uses the gutter layout");
        check(clockPx() < theme.fontLarge, "100 px header shrinks the clock");
        check(clockPx() >= theme.fontNormal + 2, "gutter clock stays readable");
        check(area->height() <= 52, "gutter header keeps the two-row height");
        checkLayout(100);
        checkGlyphInk(100);

        const int timeCenter = 2 * time->parentWidget()->mapTo(area, QPoint(0, 0)).x() +
                               time->parentWidget()->width();
        const int dateCenter = 2 * dateHost->mapTo(area, QPoint(0, 0)).x() + dateHost->width();
        check(std::abs(timeCenter - dateCenter) <= 2,
              "gutter keeps the clock and date centred on each other");
        for (QToolButton *button : buttons) {
            const int buttonLeft = button->mapTo(area, QPoint(0, 0)).x();
            const int dateRight = dateHost->mapTo(area, QPoint(0, 0)).x() + dateHost->width();
            check(buttonLeft >= dateRight, "gutter buttons sit to the right of the date");
        }

        // The clock update recreates the date labels every tick. They must not
        // collapse once the header is already sized: a widget added to a
        // visible parent starts hidden, and a hidden layout item measures 0.
        panel->update();
        QApplication::processEvents();
        QLabel *tickedDate = labelWithRole(root, "clock-date");
        check(tickedDate != nullptr, "clock tick restores the date labels");
        check(dateHost->width() > 0, "date host keeps its width after a clock tick");
        if (tickedDate) {
            const QRect tickedRect(tickedDate->mapTo(area, QPoint(0, 0)), tickedDate->size());
            check(tickedRect.width() > 0 && tickedRect.height() > 0,
                  "date labels keep a non-empty size after a clock tick");
            check(area->rect().contains(tickedRect),
                  "date labels stay inside the header after a clock tick");
        }
        checkLayout(100);

        setThickness(90);
        check(mode() == QLatin1String("actions"),
              "90 px header moves the actions to their own row");
        check(area->height() > 52, "action row grows the header");
        checkLayout(90);
        checkGlyphInk(90);

        setThickness(80);
        check(mode() == QLatin1String("actions"), "80 px header still uses the action row");
        checkLayout(80);
        checkGlyphInk(80);

        // Switching thickness only re-lays the header out; it never rebuilds it.
        check(root->findChild<QWidget *>(QStringLiteral("headerArea")) == area,
              "thickness changes reuse the header widget");
        setThickness(136);
        check(clockPx() == theme.fontLarge, "widening restores the full clock size");
        checkGlyphInk(136);
    }

    if (failures == 0)
        std::cout << "header panel tests passed\n";
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
