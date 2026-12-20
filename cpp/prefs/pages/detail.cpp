#include "detail.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QVector>

#include <algorithm>
#include <memory>
#include <utility>

#include "slider_row.h"
#include "bridge.h"
#include "detail_helpers.h"
#include "prefs_window.h"
#include "widgets.h"

namespace xerotop {
namespace {

// ---- header slot rows ------------------------------------------------------

struct HeaderSlotRow {
    QString slot;
    QString icon;
    QString command;
    QString color;
};

QString tableString(const toml::table &table, const char *key, const QString &fallback = {}) {
    if (const toml::node *node = table.get(key)) {
        if (const auto value = node->value<std::string>())
            return QString::fromStdString(*value);
    }
    return fallback;
}

const QVector<QPair<QString, QString>> &headerSlots() {
    static const QVector<QPair<QString, QString>> names = {
        {QStringLiteral("time-left"), QObject::tr("time ◀")},
        {QStringLiteral("time-right"), QObject::tr("time ▶")},
        {QStringLiteral("date-left"), QObject::tr("date ◀")},
        {QStringLiteral("date-right"), QObject::tr("date ▶")},
    };
    return names;
}

QVector<HeaderSlotRow> loadHeaderRows(PrefsWindow *window) {
    QVector<HeaderSlotRow> rows;
    if (const toml::array *array = window->doc().getArray("header_button")) {
        for (const toml::node &node : *array) {
            const toml::table *table = node.as_table();
            if (!table)
                continue;
            HeaderSlotRow row;
            row.slot = tableString(*table, "slot");
            row.icon = tableString(*table, "icon");
            row.command = tableString(*table, "command");
            row.color = tableString(*table, "color");
            if (!row.slot.isEmpty())
                rows.push_back(row);
        }
    }

    if (rows.isEmpty()) {
        // Show what the bar is actually rendering: the two built-in buttons.
        const QString lock =
            window->doc().getString("actions.lock", QStringLiteral("loginctl lock-session"));
        for (const HeaderButtonRow &button : defaultHeaderButtonsFor(lock.toStdString()))
            rows.push_back({qs(button.slot), qs(button.icon), qs(button.command),
                            qs(button.color)});
    }

    // The editor always shows all four slots; empty ones write nothing.
    for (const auto &[slot, label] : headerSlots()) {
        Q_UNUSED(label)
        const bool present = std::any_of(rows.cbegin(), rows.cend(),
                                         [&slot](const HeaderSlotRow &row) {
                                             return row.slot == slot;
                                         });
        if (!present)
            rows.push_back({slot, {}, {}, {}});
    }
    return rows;
}

void writeHeaderRows(PrefsWindow *window, const QVector<HeaderSlotRow> &rows) {
    toml::array *array = window->doc().ensureArray("header_button");
    array->clear();
    for (const HeaderSlotRow &row : rows) {
        // A slot with neither glyph nor command is disabled (the bar then
        // renders nothing there), so don't persist an empty entry.
        if (row.icon.isEmpty() && row.command.isEmpty())
            continue;
        toml::table table;
        table.insert("slot", row.slot.toStdString());
        table.insert("icon", row.icon.toStdString());
        table.insert("command", row.command.toStdString());
        if (!row.color.isEmpty())
            table.insert("color", row.color.toStdString());
        array->push_back(std::move(table));
    }
    window->markDirty(QStringLiteral("header_button"));
}

int rowForSlot(const QVector<HeaderSlotRow> &rows, const QString &slot) {
    for (int i = 0; i < rows.size(); ++i) {
        if (rows[i].slot == slot)
            return i;
    }
    return -1;
}

QWidget *headerSlotRow(PrefsWindow *window, const std::shared_ptr<QVector<HeaderSlotRow>> &rows,
                       const QString &slot) {
    const int index = rowForSlot(*rows, slot);
    HeaderSlotRow current = index >= 0 ? rows->at(index) : HeaderSlotRow{slot, {}, {}, {}};

    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto *picker = new HeaderGlyphPicker(
        window->themeDoc().getString("font_family",
                                     QStringLiteral("FiraCode Nerd Font Mono")));
    // An empty stored icon renders as the command's default glyph, so show that
    // effective icon (the stored value stays empty until the user picks one).
    const QString effectiveIcon = current.icon.isEmpty()
                                      ? qs(defaultGlyphForCommand(current.command.toStdString()))
                                      : current.icon;
    picker->setGlyph(effectiveIcon);

    auto *command = new QLineEdit;
    command->setText(current.command);
    command->setPlaceholderText(QObject::tr("command, or @menu, or blank"));

    auto *swatch = new ColorSwatch(QColor(current.color.isEmpty() ? QStringLiteral("#99aabb")
                                                                 : current.color));

    // Keep the command readable at the minimum window width; the 2:1 stretch
    // still gives it most of the extra space when the window grows.
    picker->setMinimumWidth(160);
    command->setMinimumWidth(200);

    layout->addWidget(picker, 1);
    layout->addWidget(command, 2);
    layout->addWidget(swatch);

    auto store = [window, rows, picker, command, swatch, slot] {
        const int i = rowForSlot(*rows, slot);
        if (i < 0)
            return;
        HeaderSlotRow &row = (*rows)[i];
        row.icon = picker->glyph();
        row.command = command->text();
        row.color = swatch->color().name(QColor::HexRgb);
        writeHeaderRows(window, *rows);
    };

    QObject::connect(picker, &HeaderGlyphPicker::glyphChanged, row, [store](const QString &) {
        store();
    });
    QObject::connect(command, &QLineEdit::editingFinished, row, store);
    QObject::connect(swatch, &ColorSwatch::picked, row, [store, swatch](const QColor &color) {
        const QColor chosen = QColorDialog::getColor(color, swatch, QObject::tr("Icon colour"));
        if (!chosen.isValid())
            return;
        swatch->setColor(chosen);
        store();
    });

    return row;
}

// ---- detail builders -------------------------------------------------------

QWidget *headerDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addLineEdit(form, QObject::tr("Time format"),
                window->doc().getString(panelPath(index, QStringLiteral("time_format")).toStdString()),
                QStringLiteral("%I:%M %p"),
                [window, index](const QString &value) {
                    const QString path = panelPath(index, QStringLiteral("time_format"));
                    if (value.trimmed().isEmpty())
                        window->doc().erase(path.toStdString());
                    else
                        window->doc().setString(path.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });

    addLineEdit(form, QObject::tr("Date format"),
                window->doc().getString(panelPath(index, QStringLiteral("date_format")).toStdString()),
                QStringLiteral("%a %d %b"),
                [window, index](const QString &value) {
                    const QString path = panelPath(index, QStringLiteral("date_format"));
                    if (value.trimmed().isEmpty())
                        window->doc().erase(path.toStdString());
                    else
                        window->doc().setString(path.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });

    const QString hostPath = panelPath(index, QStringLiteral("show_hostname"));
    const bool showHost = window->doc().getBool(hostPath.toStdString(), false);
    auto *hostCheck = addCheck(form, QObject::tr("Show hostname"), showHost,
                               [window, hostPath](bool on) {
                                   window->doc().setBool(hostPath.toStdString(), on);
                                   window->markDirty(QStringLiteral("panel"));
                               });
    auto *shortCheck = addCheck(
        form, QObject::tr("Short name"),
        window->doc().getBool(panelPath(index, QStringLiteral("short_hostname")).toStdString(), false),
        [window, index](bool on) {
            window->doc().setBool(
                panelPath(index, QStringLiteral("short_hostname")).toStdString(), on);
            window->markDirty(QStringLiteral("panel"));
        });
    auto *hostFont = addCombo(
        form, QObject::tr("Font size"),
        {{QObject::tr("Small"), "small"}, {QObject::tr("Medium"), "medium"},
         {QObject::tr("Large"), "large"}},
        window->doc().getString(panelPath(index, QStringLiteral("hostname_font")).toStdString(),
                                QStringLiteral("small")),
        [window, index](const QString &value) {
            window->doc().setString(
                panelPath(index, QStringLiteral("hostname_font")).toStdString(), value);
            window->markDirty(QStringLiteral("panel"));
        });
    auto *hostColor = addCombo(
        form, QObject::tr("Colour"),
        {{QObject::tr("Muted"), "muted"}, {QObject::tr("Label"), "label"},
         {QObject::tr("Value"), "value"}},
        window->doc().getString(panelPath(index, QStringLiteral("hostname_color")).toStdString(),
                                QStringLiteral("muted")),
        [window, index](const QString &value) {
            window->doc().setString(
                panelPath(index, QStringLiteral("hostname_color")).toStdString(), value);
            window->markDirty(QStringLiteral("panel"));
        });

    auto setHostRows = [form, shortCheck, hostFont, hostColor](bool on) {
        form->setRowVisible(shortCheck, on);
        form->setRowVisible(hostFont, on);
        form->setRowVisible(hostColor, on);
    };
    setHostRows(showHost);
    QObject::connect(hostCheck, &QCheckBox::toggled, content, setHostRows);

    const QString kernelPath = panelPath(index, QStringLiteral("show_kernel"));
    const bool showKernel = window->doc().getBool(kernelPath.toStdString(), false);
    auto *kernelCheck = addCheck(form, QObject::tr("Show kernel"), showKernel,
                                 [window, kernelPath](bool on) {
                                     window->doc().setBool(kernelPath.toStdString(), on);
                                     window->markDirty(QStringLiteral("panel"));
                                 });
    auto *kernelFormat = addCombo(
        form, QObject::tr("Kernel format"),
        {{QObject::tr("OS + full version"), "os-full"},
         {QObject::tr("OS + short version"), "os-short"},
         {QObject::tr("OS only"), "os-only"},
         {QObject::tr("Full version"), "full"},
         {QObject::tr("Short version"), "short"}},
        window->doc().getString(panelPath(index, QStringLiteral("kernel_format")).toStdString(),
                                QStringLiteral("os-full")),
        [window, index](const QString &value) {
            window->doc().setString(
                panelPath(index, QStringLiteral("kernel_format")).toStdString(), value);
            window->markDirty(QStringLiteral("panel"));
        });
    auto *kernelFont = addCombo(
        form, QObject::tr("Kernel font"),
        {{QObject::tr("Small"), "small"}, {QObject::tr("Medium"), "medium"},
         {QObject::tr("Large"), "large"}},
        window->doc().getString(panelPath(index, QStringLiteral("kernel_font")).toStdString(),
                                QStringLiteral("small")),
        [window, index](const QString &value) {
            window->doc().setString(
                panelPath(index, QStringLiteral("kernel_font")).toStdString(), value);
            window->markDirty(QStringLiteral("panel"));
        });
    auto *kernelColor = addCombo(
        form, QObject::tr("Kernel colour"),
        {{QObject::tr("Muted"), "muted"}, {QObject::tr("Label"), "label"},
         {QObject::tr("Value"), "value"}},
        window->doc().getString(panelPath(index, QStringLiteral("kernel_color")).toStdString(),
                                QStringLiteral("muted")),
        [window, index](const QString &value) {
            window->doc().setString(
                panelPath(index, QStringLiteral("kernel_color")).toStdString(), value);
            window->markDirty(QStringLiteral("panel"));
        });

    auto setKernelRows = [form, kernelFormat, kernelFont, kernelColor](bool on) {
        form->setRowVisible(kernelFormat, on);
        form->setRowVisible(kernelFont, on);
        form->setRowVisible(kernelColor, on);
    };
    setKernelRows(showKernel);
    QObject::connect(kernelCheck, &QCheckBox::toggled, content, setKernelRows);

    addCheck(form, QObject::tr("Host/kernel above clock"),
             window->doc().getBool(panelPath(index, QStringLiteral("host_above_clock")).toStdString(),
                                   false),
             [window, index](bool on) {
                 window->doc().setBool(
                     panelPath(index, QStringLiteral("host_above_clock")).toStdString(), on);
                 window->markDirty(QStringLiteral("panel"));
             });

    addSection(form,
               QObject::tr("Icons — a glyph + command per slot. '@menu' = power popover; "
                           "blank = none."));
    auto rows = std::make_shared<QVector<HeaderSlotRow>>(loadHeaderRows(window));
    for (const auto &[slot, label] : headerSlots())
        form->addRow(label, headerSlotRow(window, rows, slot));

    addSection(form, QObject::tr("Power-menu commands (run by the @menu popover)"));
    const struct {
        const char *key;
        QString label;
        const char *fallback;
    } commands[] = {
        {"lock", QObject::tr("Lock"), "loginctl lock-session"},
        {"logout", QObject::tr("Logout"), "loginctl terminate-session \"$XDG_SESSION_ID\""},
        {"reboot", QObject::tr("Reboot"), "systemctl reboot"},
        {"shutdown", QObject::tr("Shutdown"), "systemctl poweroff"},
    };
    for (const auto &command : commands) {
        const QString path = QStringLiteral("actions.") + QLatin1String(command.key);
        addLineEdit(
            form, command.label,
            window->doc().getString(path.toStdString(), QString::fromUtf8(command.fallback)), {},
            [window, path](const QString &value) {
                window->doc().setString(path.toStdString(), value);
                window->markDirty(QStringLiteral("actions"));
            });
    }

    return content;
}

QWidget *clockDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addLineEdit(form, QObject::tr("Time format"),
                window->doc().getString(panelPath(index, QStringLiteral("time_format")).toStdString()),
                QStringLiteral("%I:%M %p"),
                [window, index](const QString &value) {
                    const QString path = panelPath(index, QStringLiteral("time_format"));
                    if (value.trimmed().isEmpty())
                        window->doc().erase(path.toStdString());
                    else
                        window->doc().setString(path.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });

    addLineEdit(form, QObject::tr("Date format"),
                window->doc().getString(panelPath(index, QStringLiteral("date_format")).toStdString()),
                QStringLiteral("%a %d %b"),
                [window, index](const QString &value) {
                    const QString path = panelPath(index, QStringLiteral("date_format"));
                    if (value.trimmed().isEmpty())
                        window->doc().erase(path.toStdString());
                    else
                        window->doc().setString(path.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });

    return content;
}

QWidget *weatherDetail(PrefsWindow *window) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addLineEdit(form, QObject::tr("Location"),
                window->doc().getString("weather.location"), QStringLiteral("city or lat,lon — blank = auto by IP"),
                [window](const QString &value) {
                    window->doc().setString("weather.location", value);
                    window->markDirty(QStringLiteral("weather"));
                });

    addCombo(form, QObject::tr("Units"),
             {{QObject::tr("Auto"), "auto"}, {QObject::tr("°C"), "c"}, {QObject::tr("°F"), "f"}},
             window->doc().getString("weather.units", QStringLiteral("auto")),
             [window](const QString &value) {
                 window->doc().setString("weather.units", value);
                 window->markDirty(QStringLiteral("weather"));
             });

    addDoubleSpin(form, QObject::tr("Refresh"), window->doc().getDouble("weather.interval_min", 30.0),
                  5.0, 240.0, 5.0, 0, QObject::tr(" min"), [window](double value) {
                      window->doc().setDouble("weather.interval_min", value);
                      window->markDirty(QStringLiteral("weather"));
                  });

    addCheck(form, QObject::tr("Show condition text (else icon + temp only; report on hover)"),
             window->doc().getBool("weather.show_condition", false), [window](bool on) {
                 window->doc().setBool("weather.show_condition", on);
                 window->markDirty(QStringLiteral("weather"));
             });

    return content;
}

QWidget *mailDetail(PrefsWindow *window) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addLineEdit(form, QObject::tr("Maildir"), window->doc().getString("mail.dir"),
                QStringLiteral("maildir root — blank = ~/.maildir"), [window](const QString &value) {
                    window->doc().setString("mail.dir", value);
                    window->markDirty(QStringLiteral("mail"));
                });
    addLineEdit(form, QObject::tr("Click command"), window->doc().getString("mail.command"),
                QStringLiteral("command run on click"), [window](const QString &value) {
                    window->doc().setString("mail.command", value);
                    window->markDirty(QStringLiteral("mail"));
                });
    addDoubleSpin(form, QObject::tr("Recount every"),
                  window->doc().getDouble("mail.interval_s", 15.0), 1.0, 600.0, 1.0, 0,
                  QObject::tr(" s"), [window](double value) {
                      window->doc().setDouble("mail.interval_s", value);
                      window->markDirty(QStringLiteral("mail"));
                  });

    return content;
}

QWidget *trayDetail(PrefsWindow *window) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addSpin(form, QObject::tr("Icons per row"), static_cast<int>(window->doc().getInt("tray.columns", 8)),
            1, 32, {}, [window](int value) {
                window->doc().setInt("tray.columns", value);
                window->markDirty(QStringLiteral("tray"));
            });
    addSpin(form, QObject::tr("Icon size"), static_cast<int>(window->doc().getInt("tray.icon_size", 18)),
            8, 64, QObject::tr(" px"), [window](int value) {
                window->doc().setInt("tray.icon_size", value);
                window->markDirty(QStringLiteral("tray"));
            });

    return content;
}

QWidget *tasksDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addShowLabelRow(window, form, index);

    const QString iconsPath = panelPath(index, QStringLiteral("icons_only"));
    const bool iconsOnly = window->doc().getBool(iconsPath.toStdString(), false);
    auto *iconsCheck =
        addCheck(form, QObject::tr("Icons only (dock-style grid, titles on hover)"), iconsOnly,
                 [window, iconsPath](bool on) {
                     window->doc().setBool(iconsPath.toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });

    const QString columnsPath = panelPath(index, QStringLiteral("columns"));
    auto *columns = addSpin(form, QObject::tr("Icons per row"),
                            static_cast<int>(window->doc().getInt(columnsPath.toStdString(), 1)), 1,
                            32, {}, [window, columnsPath](int value) {
                                window->doc().setInt(columnsPath.toStdString(), value);
                                window->markDirty(QStringLiteral("panel"));
                            });
    columns->setEnabled(iconsOnly);
    QObject::connect(iconsCheck, &QCheckBox::toggled, columns, &QWidget::setEnabled);

    const QString sizePath = panelPath(index, QStringLiteral("icon_size"));
    addSpin(form, QObject::tr("Icon size"),
            static_cast<int>(window->doc().getInt(sizePath.toStdString(), 16)), 8, 64,
            QObject::tr(" px"), [window, sizePath](int value) {
                window->doc().setInt(sizePath.toStdString(), value);
                window->markDirty(QStringLiteral("panel"));
            });

    return content;
}

QWidget *volumeDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addIntervalRow(window, form, index);

    const QString stepPath = panelPath(index, QStringLiteral("scroll_step"));
    addDoubleSpin(form, QObject::tr("Scroll step"),
                  window->doc().getDouble(stepPath.toStdString(), 2.0), 0.5, 50.0, 0.5, 1,
                  QStringLiteral(" %"), [window, stepPath](double value) {
                      window->doc().setDouble(stepPath.toStdString(), value);
                      window->markDirty(QStringLiteral("panel"));
                  });

    addLineEdit(form, QObject::tr("Right-click mixer"), window->doc().getString("actions.mixer"),
                QStringLiteral("command launched when the meter is right-clicked"),
                [window](const QString &value) {
                    window->doc().setString("actions.mixer", value);
                    window->markDirty(QStringLiteral("actions"));
                });

    return content;
}

QWidget *brightnessDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addIntervalRow(window, form, index);

    const QString stepPath = panelPath(index, QStringLiteral("scroll_step"));
    addDoubleSpin(form, QObject::tr("Scroll step"),
                  window->doc().getDouble(stepPath.toStdString(), 5.0), 0.5, 50.0, 0.5, 1,
                  QStringLiteral(" %"), [window, stepPath](double value) {
                      window->doc().setDouble(stepPath.toStdString(), value);
                      window->markDirty(QStringLiteral("panel"));
                  });

    return content;
}

QWidget *topDetail(PrefsWindow *window, int index) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addIntervalRow(window, form, index);
    addShowLabelRow(window, form, index);

    const QString countPath = panelPath(index, QStringLiteral("count"));
    addSpin(form, QObject::tr("Processes shown"),
            static_cast<int>(window->doc().getInt(countPath.toStdString(), 5)), 1, 20, {},
            [window, countPath](int value) {
                window->doc().setInt(countPath.toStdString(), value);
                window->markDirty(QStringLiteral("panel"));
            });

    if (barIsHorizontal(window)) {
        const QString columnsPath = panelPath(index, QStringLiteral("columns"));
        addSpin(form, QObject::tr("Items per column"),
                static_cast<int>(window->doc().getInt(columnsPath.toStdString(), 1)), 1, 20, {},
                [window, columnsPath](int value) {
                    window->doc().setInt(columnsPath.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });
    }

    return content;
}

QWidget *genericDetail(PrefsWindow *window, int index, const QString &kind) {
    QFormLayout *form = nullptr;
    QWidget *content = detailContainer(&form);

    addIntervalRow(window, form, index);
    if (kindHasLabelToggle(kind))
        addShowLabelRow(window, form, index);
    if (kindHasGraph(kind)) {
        const bool compact = kind == QLatin1String("net") || kind == QLatin1String("disk") ||
                             kind == QLatin1String("sensors");
        addGraphRows(window, form, index, compact);
        addOverlayCornerRow(window, form, index, kind);
    }

    if (kind == QLatin1String("net")) {
        const QString ledsPath = panelPath(index, QStringLiteral("net_leds"));
        auto *leds = addCombo(
            form, QObject::tr("Traffic LEDs"),
            {{QObject::tr("Auto (image decal)"), QString()},
             {QObject::tr("Off"), QStringLiteral("off")},
             {QObject::tr("Dots"), QStringLiteral("dots")},
             {QObject::tr("Rectangles"), QStringLiteral("rect")}},
            window->doc().getString(ledsPath.toStdString()),
            [window, ledsPath](const QString &value) {
                if (value.isEmpty())
                    window->doc().erase(ledsPath.toStdString());
                else
                    window->doc().setString(ledsPath.toStdString(), value);
                window->markDirty(QStringLiteral("panel"));
            });
        leds->setObjectName(QStringLiteral("panel.%1.net_leds").arg(index));
        leds->setToolTip(QObject::tr(
            "RX/TX activity indicators. Auto shows the theme's image decal when one exists. "
            "Dots/Rectangles draw small lamps without artwork (RX uses the cyan graph colour, "
            "TX uses amber, inactive uses the muted colour) and keep them out of the text. "
            "Off hides them."));

        const QString path = panelPath(index, QStringLiteral("human_readable"));
        addCheck(form, QObject::tr("Human-readable (K→M/G once raw exceeds 4 digits)"),
                 window->doc().getBool(path.toStdString(), true), [window, path](bool on) {
                     window->doc().setBool(path.toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });
    } else if (kind == QLatin1String("disk")) {
        addCheck(form, QObject::tr("Show capacity (usage bar + used/total)"),
                 window->doc().getBool(
                     panelPath(index, QStringLiteral("show_capacity")).toStdString(), true),
                 [window, index](bool on) {
                     window->doc().setBool(
                         panelPath(index, QStringLiteral("show_capacity")).toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });
        addCheck(form, QObject::tr("Show R/W rate"),
                 window->doc().getBool(
                     panelPath(index, QStringLiteral("show_disk_total")).toStdString(), false),
                 [window, index](bool on) {
                     window->doc().setBool(
                         panelPath(index, QStringLiteral("show_disk_total")).toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });
        const QString overlayPath = panelPath(index, QStringLiteral("overlay_text"));
        auto *overlayCheck =
            addCheck(form, QObject::tr("Draw R/W rate over the graph"),
                     window->doc().getBool(overlayPath.toStdString(), false),
                     [window, overlayPath](bool on) {
                         window->doc().setBool(overlayPath.toStdString(), on);
                         window->markDirty(QStringLiteral("panel"));
                     });
        overlayCheck->setToolTip(QObject::tr(
            "Requires Show R/W rate. On: the rate is painted over the lower chart at the "
            "corner selected below. Off: it sits below the charts."));
    } else if (kind == QLatin1String("gpu")) {
        const QString path = panelPath(index, QStringLiteral("overlay_text"));
        auto *check = addCheck(form, QObject::tr("Draw VRAM usage over the graph"),
                               window->doc().getBool(path.toStdString(), false),
                               [window, path](bool on) {
                                   window->doc().setBool(path.toStdString(), on);
                                   window->markDirty(QStringLiteral("panel"));
                               });
        check->setToolTip(QObject::tr(
            "On: the GPU reading is painted over the chart at the corner selected below. "
            "Off: it sits below the chart."));
    } else if (kind == QLatin1String("cpu")) {
        const QString corePath = panelPath(index, QStringLiteral("core"));
        addSpin(form, QObject::tr("Core (-1 = all, 0 = CPU0, 1 = CPU1, …)"),
                static_cast<int>(window->doc().getInt(corePath.toStdString(), -1)), -1, 255, {},
                [window, corePath](int value) {
                    window->doc().setInt(corePath.toStdString(), value);
                    window->markDirty(QStringLiteral("panel"));
                });
        const QString barPath = panelPath(index, QStringLiteral("show_bar"));
        auto *barCheck = addCheck(form, QObject::tr("Show usage bar below graph"),
                                  window->doc().getBool(barPath.toStdString(), false),
                                  [window, barPath](bool on) {
                                      window->doc().setBool(barPath.toStdString(), on);
                                      window->markDirty(QStringLiteral("panel"));
                                  });
        barCheck->setToolTip(QObject::tr(
            "Draw a horizontal CPU usage bar below the graph (GKrellM-style level meter)."));

        const QString stackPath = panelPath(index, QStringLiteral("cpu_stack"));
        const bool stackOn = window->doc().getBool(stackPath.toStdString(), false);
        auto *stackCheck = addCheck(form, QObject::tr("Stack CPU chart (user / sys / nice)"),
                                    stackOn, [window, stackPath](bool on) {
                                        if (on)
                                            window->doc().setBool(stackPath.toStdString(), true);
                                        else
                                            window->doc().erase(stackPath.toStdString());
                                        window->markDirty(QStringLiteral("panel"));
                                    });
        stackCheck->setToolTip(QObject::tr(
            "GKrellM-style stacked user/sys/nice CPU chart. Works for the aggregate panel "
            "and for a specific CPU core. Changing this rebuilds the panel and resets its "
            "graph history. Default off keeps the current single-series CPU chart."));

        const QString omitNicePath = panelPath(index, QStringLiteral("omit_nice"));
        auto *omitNiceCheck = addCheck(form, QObject::tr("Omit nice from CPU total"),
                                       window->doc().getBool(omitNicePath.toStdString(), false),
                                       [window, omitNicePath](bool on) {
                                           if (on)
                                               window->doc().setBool(omitNicePath.toStdString(), true);
                                           else
                                               window->doc().erase(omitNicePath.toStdString());
                                           window->markDirty(QStringLiteral("panel"));
                                       });
        omitNiceCheck->setToolTip(QObject::tr(
            "Only used when CPU stacking is enabled. Excludes nice from the reading/bar total "
            "and bar (the nice series remains on the chart)."));
        omitNiceCheck->setEnabled(stackOn);
        QObject::connect(stackCheck, &QCheckBox::toggled, omitNiceCheck, &QWidget::setEnabled);

        addSection(form, QObject::tr("GKrellM-style fast bar (optional)"));
        const QString barIntervalPath = panelPath(index, QStringLiteral("bar_interval"));
        const bool fastBarOn = window->doc().getDouble(barIntervalPath.toStdString(), 0.0) > 0.0;
        auto *fastCheck = addCheck(
            form, QObject::tr("Update bar independently of the chart"), fastBarOn,
            [window, barIntervalPath](bool on) {
                if (on)
                    window->doc().setDouble(barIntervalPath.toStdString(), 0.1);
                else
                    window->doc().erase(barIntervalPath.toStdString());
                window->markDirty(QStringLiteral("panel"));
            });
        fastCheck->setToolTip(QObject::tr(
            "GKrellM behavior: refresh the bar at a fast interval while the reading and chart "
            "keep the panel interval. Sample deltas drive an EMA-smoothed krell."));
        auto *intervalSpin = addDoubleSpin(
            form, QObject::tr("Bar update interval"),
            window->doc().getDouble(barIntervalPath.toStdString(), 0.1), 0.05, 10.0, 0.05, 2,
            QObject::tr(" s"), [window, barIntervalPath](double value) {
                window->doc().setDouble(barIntervalPath.toStdString(), value);
                window->markDirty(QStringLiteral("panel"));
            });
        intervalSpin->setEnabled(fastBarOn);
        QObject::connect(fastCheck, &QCheckBox::toggled, intervalSpin,
                         [intervalSpin](bool on) { intervalSpin->setEnabled(on); });

        const QString emaPath = panelPath(index, QStringLiteral("bar_ema_period"));
        auto *emaSpin = addSpin(
            form, QObject::tr("Krell EMA period (0/1 = raw)"),
            static_cast<int>(window->doc().getInt(emaPath.toStdString(), 3)), 0, 20, {},
            [window, emaPath](int value) {
                if (value == 3)
                    window->doc().erase(emaPath.toStdString());
                else
                    window->doc().setInt(emaPath.toStdString(), value);
                window->markDirty(QStringLiteral("panel"));
            });
        emaSpin->setToolTip(QObject::tr(
            "Weight 2/(period+1). GKrellM's panel default is 3; 0 or 1 disables smoothing."));
        emaSpin->setEnabled(fastBarOn);
        QObject::connect(fastCheck, &QCheckBox::toggled, emaSpin,
                         [emaSpin](bool on) { emaSpin->setEnabled(on); });
    } else if (kind == QLatin1String("uptime")) {
        addCheck(form, QObject::tr("Show icon"),
                 window->doc().getBool(
                     panelPath(index, QStringLiteral("show_icon")).toStdString(), true),
                 [window, index](bool on) {
                     window->doc().setBool(
                         panelPath(index, QStringLiteral("show_icon")).toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });
        addCheck(form, QObject::tr("Show load averages (1 / 5 / 15 min)"),
                 window->doc().getBool(
                     panelPath(index, QStringLiteral("show_load")).toStdString(), false),
                 [window, index](bool on) {
                     window->doc().setBool(
                         panelPath(index, QStringLiteral("show_load")).toStdString(), on);
                     window->markDirty(QStringLiteral("panel"));
                 });
    }

    return content;
}

} // namespace

QWidget *buildPanelDetail(PrefsWindow *window, int index, QWidget *parent) {
    const QString kind =
        window->doc().getString(panelPath(index, QStringLiteral("type")).toStdString());
    QWidget *content = nullptr;

    if (kind == QLatin1String("header"))
        content = headerDetail(window, index);
    else if (kind == QLatin1String("clock"))
        content = clockDetail(window, index);
    else if (kind == QLatin1String("sensors"))
        content = buildSensorsDetail(window, index);
    else if (kind == QLatin1String("weather") || kind == QLatin1String("wx"))
        content = weatherDetail(window);
    else if (kind == QLatin1String("mail"))
        content = mailDetail(window);
    else if (kind == QLatin1String("tray"))
        content = trayDetail(window);
    else if (kind == QLatin1String("tasks"))
        content = tasksDetail(window, index);
    else if (kind == QLatin1String("volume"))
        content = volumeDetail(window, index);
    else if (kind == QLatin1String("brightness"))
        content = brightnessDetail(window, index);
    else if (kind == QLatin1String("top"))
        content = topDetail(window, index);
    else
        content = genericDetail(window, index, kind);


    if (parent && content->parent() != parent)
        content->setParent(parent);
    return content;
}

} // namespace xerotop
