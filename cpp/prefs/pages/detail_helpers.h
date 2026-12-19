#pragma once

#include <QList>
#include <QPair>
#include <QString>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLineEdit;
class QSpinBox;
class QWidget;

namespace xerotop {

class PrefsWindow;

/// A detail pane: a content widget with a form layout at its top. Extra rows
/// (lists, slot editors) are appended to the content widget's own layout.
QWidget *detailContainer(QFormLayout **form);

/// A bold section heading that spans the form's two columns.
void addSection(QFormLayout *form, const QString &title);

QSpinBox *addSpin(QFormLayout *form, const QString &label, int value, int minimum, int maximum,
                  const QString &suffix, const std::function<void(int)> &onEdit, int step = 1);
QDoubleSpinBox *addDoubleSpin(QFormLayout *form, const QString &label, double value,
                              double minimum, double maximum, double step, int decimals,
                              const QString &suffix, const std::function<void(double)> &onEdit);
QLineEdit *addLineEdit(QFormLayout *form, const QString &label, const QString &value,
                       const QString &placeholder,
                       const std::function<void(const QString &)> &onEdit);
QCheckBox *addCheck(QFormLayout *form, const QString &label, bool checked,
                    const std::function<void(bool)> &onEdit);
QComboBox *addCombo(QFormLayout *form, const QString &label,
                    const QList<QPair<QString, QString>> &items, const QString &current,
                    const std::function<void(const QString &)> &onEdit);

/// Shared choices for a theme or panel overlay-corner combo. `unsetLabel` is
/// the data-empty entry (theme auto, or panel "inherit theme"); `includeAuto`
/// adds the panel-only explicit `auto` override.
QList<QPair<QString, QString>> overlayCornerItems(const QString &unsetLabel, bool includeAuto);

/// The rows every polled panel shares.
void addIntervalRow(PrefsWindow *window, QFormLayout *form, int index);
void addShowLabelRow(PrefsWindow *window, QFormLayout *form, int index);
void addGraphRows(PrefsWindow *window, QFormLayout *form, int index, bool compact = false);
void addOverlayCornerRow(PrefsWindow *window, QFormLayout *form, int index, const QString &kind);

/// Optional warning/alarm limits for panels with an alert runtime. `0` means
/// unset, and setting a row back to `0` erases its TOML key. Unsupported kinds
/// get no rows, so opening prefs never materialises a threshold key.
void addGraphScaleRows(PrefsWindow *window, QFormLayout *form, int index, const QString &kind);
void addTextFormatRow(PrefsWindow *window, QFormLayout *form, int index, const QString &kind);
void addAlertRows(PrefsWindow *window, QFormLayout *form, int index, const QString &kind);

QString panelPath(int index, const QString &key);
bool barIsHorizontal(PrefsWindow *window);
bool kindHasGraph(const QString &kind);
bool kindHasLabelToggle(const QString &kind);

/// Build the sensors editor (kept separate: it owns an editable row list).
QWidget *buildSensorsDetail(PrefsWindow *window, int index);

} // namespace xerotop
