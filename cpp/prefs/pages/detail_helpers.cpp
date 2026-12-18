#include "detail_helpers.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFont>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QWidget>

#include <memory>
#include <utility>

#include "slider_row.h"
#include "bridge.h"
#include "prefs_window.h"

namespace xerotop {

QWidget *detailContainer(QFormLayout **form) {
    auto *content = new QWidget;
    auto *layout = new QFormLayout(content);
    layout->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->setVerticalSpacing(6);
    if (form)
        *form = layout;
    return content;
}

void addSection(QFormLayout *form, const QString &title) {
    auto *label = new QLabel(title);
    QFont font = label->font();
    font.setBold(true);
    label->setFont(font);
    label->setContentsMargins(0, 10, 0, 2);
    form->addRow(label);
}

QSpinBox *addSpin(QFormLayout *form, const QString &label, int value, int minimum, int maximum,
                  const QString &suffix, const std::function<void(int)> &onEdit, int step) {
    auto *spin = new QSpinBox;
    spin->setRange(minimum, maximum);
    spin->setSingleStep(step);
    spin->setSuffix(suffix);
    spin->setValue(value);
    form->addRow(label, spin);
    QObject::connect(spin, &QSpinBox::valueChanged, spin, onEdit);
    return spin;
}

QDoubleSpinBox *addDoubleSpin(QFormLayout *form, const QString &label, double value,
                              double minimum, double maximum, double step, int decimals,
                              const QString &suffix, const std::function<void(double)> &onEdit) {
    auto *spin = new QDoubleSpinBox;
    spin->setRange(minimum, maximum);
    spin->setSingleStep(step);
    spin->setDecimals(decimals);
    spin->setSuffix(suffix);
    spin->setValue(value);
    form->addRow(label, spin);
    QObject::connect(spin, &QDoubleSpinBox::valueChanged, spin, onEdit);
    return spin;
}

QLineEdit *addLineEdit(QFormLayout *form, const QString &label, const QString &value,
                       const QString &placeholder,
                       const std::function<void(const QString &)> &onEdit) {
    auto *edit = new QLineEdit;
    edit->setText(value);
    edit->setPlaceholderText(placeholder);
    form->addRow(label, edit);
    // `editingFinished` fires on Enter and on focus-out, which is exactly the
    // GTK `activate` + focus-leave pair: typing a whole command does not apply
    // (and rebuild the bar) on every keystroke. Track the last committed text
    // so reverting to the original value is still written.
    auto last = std::make_shared<QString>(value);
    QObject::connect(edit, &QLineEdit::editingFinished, edit, [edit, last, onEdit] {
        if (edit->text() == *last)
            return;
        *last = edit->text();
        onEdit(edit->text());
    });
    return edit;
}

QCheckBox *addCheck(QFormLayout *form, const QString &label, bool checked,
                    const std::function<void(bool)> &onEdit) {
    auto *check = new QCheckBox(label);
    check->setChecked(checked);
    form->addRow(check);
    QObject::connect(check, &QCheckBox::toggled, check, onEdit);
    return check;
}

QComboBox *addCombo(QFormLayout *form, const QString &label,
                    const QList<QPair<QString, QString>> &items, const QString &current,
                    const std::function<void(const QString &)> &onEdit) {
    auto *combo = new QComboBox;
    for (const auto &[text, data] : items)
        combo->addItem(text, data);
    const int index = combo->findData(current);
    if (index >= 0)
        combo->setCurrentIndex(index);
    form->addRow(label, combo);
    QObject::connect(combo, &QComboBox::currentIndexChanged, combo,
            [combo, onEdit](int) { onEdit(combo->currentData().toString()); });
    return combo;
}

QString panelPath(int index, const QString &key) {
    return QStringLiteral("panel.%1.%2").arg(index).arg(key);
}

bool barIsHorizontal(PrefsWindow *window) {
    const QString edge = window->doc().getString("bar.edge", QStringLiteral("right"));
    return edge == QLatin1String("top") || edge == QLatin1String("bottom");
}

bool kindHasGraph(const QString &kind) {
    for (const PanelKindInfo &info : panelKindsList()) {
        if (qs(info.id) == kind)
            return info.graph;
    }
    return false;
}

bool kindHasLabelToggle(const QString &kind) {
    for (const PanelKindInfo &info : panelKindsList()) {
        if (qs(info.id) == kind)
            return info.labelToggle;
    }
    return false;
}

void addIntervalRow(PrefsWindow *window, QFormLayout *form, int index) {
    const QString path = panelPath(index, QStringLiteral("interval"));
    const double value = window->doc().getDouble(path.toStdString(), 1.0);
    addDoubleSpin(form, QObject::tr("Update interval"), value, 0.1, 600.0, 0.5, 1,
                  QObject::tr(" s"), [window, path](double v) {
                      window->doc().setDouble(path.toStdString(), v);
                      window->markDirty(QStringLiteral("panel"));
                  });
}

void addShowLabelRow(PrefsWindow *window, QFormLayout *form, int index) {
    const QString path = panelPath(index, QStringLiteral("show_label"));
    const bool value = window->doc().getBool(path.toStdString(), true);
    auto *check = addCheck(form, QObject::tr("Show label row"), value, [window, path](bool on) {
        window->doc().setBool(path.toStdString(), on);
        window->markDirty(QStringLiteral("panel"));
    });
    check->setToolTip(
        QObject::tr("Off: just the graphic, no label/value header (e.g. cores under cpu)"));
}

void addGraphRows(PrefsWindow *window, QFormLayout *form, int index, bool compact) {
    const QString graphPath = panelPath(index, QStringLiteral("graph"));
    auto *graph = addCheck(form, QObject::tr("Show history graph"),
                           window->doc().getBool(graphPath.toStdString(), true),
                           [window, graphPath](bool on) {
                               window->doc().setBool(graphPath.toStdString(), on);
                               window->markDirty(QStringLiteral("panel"));
                           });
    graph->setToolTip(QObject::tr("The history graph below the label row"));

    const int globalHeight = static_cast<int>(window->doc().getInt("graph_defaults.graph_height", 0));
    const int globalWindow = static_cast<int>(window->doc().getInt("graph_defaults.graph_window", 0));
    const int globalWidth = static_cast<int>(window->doc().getInt("graph_defaults.graph_width", 80));
    const int themeHeight = std::max(1, static_cast<int>(window->themeDoc().getInt("metrics.chart_height", 24)));
    const int inheritedHeight = (!compact && globalHeight > 0) ? globalHeight : (compact ? 14 : themeHeight);

    const QString heightPath = panelPath(index, QStringLiteral("graph_height"));
    auto *height = new QSpinBox;
    height->setObjectName(QStringLiteral("panel.graph_height"));
    height->setRange(0, 200);
    height->setSuffix(QObject::tr(" px"));
    height->setSpecialValueText(QObject::tr("Default (%1 px)").arg(inheritedHeight));
    const int heightValue = window->doc().getInt(heightPath.toStdString(), 0) > 0
                                ? static_cast<int>(window->doc().getInt(heightPath.toStdString(), 0))
                                : 0;
    height->setValue(heightValue);
    height->setToolTip(compact
                           ? QObject::tr("Default uses this panel's compact size. Set a value to override it.")
                           : QObject::tr("Default uses graph_defaults.graph_height, or the theme chart height when that is 0."));
    QObject::connect(height, &QSpinBox::valueChanged, window, [window, heightPath](int v) {
        if (v <= 0)
            window->doc().erase(heightPath.toStdString());
        else
            window->doc().setInt(heightPath.toStdString(), v);
        window->markDirty(QStringLiteral("panel"));
    });
    form->addRow(QObject::tr("Graph height"), height);

    const QString windowPath = panelPath(index, QStringLiteral("graph_window"));
    auto *history = new QSpinBox;
    history->setObjectName(QStringLiteral("panel.graph_window"));
    history->setRange(0, 600);
    history->setSingleStep(5);
    history->setSuffix(QObject::tr(" s"));
    history->setSpecialValueText(globalWindow > 0 ? QObject::tr("Default (%1 s)").arg(globalWindow)
                                                   : QObject::tr("Default (automatic)"));
    history->setValue(window->doc().getInt(windowPath.toStdString(), 0) > 0
                          ? static_cast<int>(window->doc().getInt(windowPath.toStdString(), 0))
                          : 0);
    history->setToolTip(QObject::tr("Default uses graph_defaults.graph_window (automatic when 0)."));
    QObject::connect(history, &QSpinBox::valueChanged, window, [window, windowPath](int v) {
        if (v <= 0)
            window->doc().erase(windowPath.toStdString());
        else
            window->doc().setInt(windowPath.toStdString(), v);
        window->markDirty(QStringLiteral("panel"));
    });
    form->addRow(QObject::tr("Graph window"), history);

    if (barIsHorizontal(window)) {
        const QString widthPath = panelPath(index, QStringLiteral("graph_width"));
        auto *width = new QSpinBox;
        width->setObjectName(QStringLiteral("panel.graph_width"));
        width->setRange(0, 400);
        width->setSingleStep(4);
        width->setSuffix(QObject::tr(" px"));
        width->setSpecialValueText(QObject::tr("Default (%1 px)").arg(globalWidth));
        const int widthValue = window->doc().getInt(widthPath.toStdString(), 0) > 0
                                   ? static_cast<int>(window->doc().getInt(widthPath.toStdString(), 0))
                                   : 0;
        width->setValue(widthValue);
        width->setToolTip(QObject::tr("Default uses graph_defaults.graph_width for horizontal bars."));
        QObject::connect(width, &QSpinBox::valueChanged, window, [window, widthPath](int v) {
            if (v <= 0)
                window->doc().erase(widthPath.toStdString());
            else
                window->doc().setInt(widthPath.toStdString(), v);
            window->markDirty(QStringLiteral("panel"));
        });
        form->addRow(QObject::tr("Graph width"), width);
    }
}

void addAlertRows(PrefsWindow *window, QFormLayout *form, int index, const QString &kind) {
    static const QList<QString> supported = {
        QStringLiteral("cpu"),      QStringLiteral("cores"),     QStringLiteral("memory"),
        QStringLiteral("gpu"),      QStringLiteral("disk"),      QStringLiteral("net"),
        QStringLiteral("sensors"),  QStringLiteral("battery"),   QStringLiteral("volume"),
        QStringLiteral("brightness"),
    };
    if (!supported.contains(kind))
        return;

    addSection(form, QObject::tr("Alerts (optional)"));
    const QString suffix = kind == QLatin1String("net") ? QObject::tr(" bytes/s")
                           : kind == QLatin1String("sensors") || kind == QLatin1String("cores")
                               ? QString()
                               : QObject::tr(" %");
    QString tip = QObject::tr(
        "Optional threshold. 0 disables the check. High limits fire at or above the value, "
        "low limits at or below it; warning uses the theme amber, alarm its red. "
        "Checks run in the panel's normal update, so edits take effect on the next sample "
        "without a rebuild.");
    if (kind == QLatin1String("net"))
        tip += QObject::tr(" The reading is combined rx+tx bytes/s.");
    else if (kind == QLatin1String("sensors"))
        tip += QObject::tr(" Each limit is compared with every sensor row in that row's units.");
    else if (kind == QLatin1String("cores"))
        tip += QObject::tr(" The reading is the average core percentage.");

    const auto addLimit = [&](const char *key, const QString &label) {
        const QString path = panelPath(index, QString::fromLatin1(key));
        auto *spin = addDoubleSpin(form, label, window->doc().getDouble(path.toStdString(), 0.0),
                                   0.0, 1000000000.0, 1.0, 2, suffix,
                                   [window, path](double value) {
                                       if (value > 0.0)
                                           window->doc().setDouble(path.toStdString(), value);
                                       else
                                           window->doc().erase(path.toStdString());
                                       window->markDirty(QStringLiteral("panel"));
                                   });
        spin->setToolTip(tip);
    };
    addLimit("warn_above", QObject::tr("Warn above"));
    addLimit("alarm_above", QObject::tr("Alarm above"));
    addLimit("warn_below", QObject::tr("Warn below"));
    addLimit("alarm_below", QObject::tr("Alarm below"));
}

} // namespace xerotop
