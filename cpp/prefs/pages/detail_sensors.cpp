#include "detail_helpers.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QVector>

#include <utility>

#include "slider_row.h"
#include "bridge.h"
#include "prefs_window.h"
#include "widgets.h"

namespace xerotop {
namespace {

struct Sensor {
    QString chip;
    QString input;
    QString label;
    QString color;
    double fanMax = 0.0;
};

QString tableString(const toml::table &table, const char *key) {
    if (const toml::node *node = table.get(key)) {
        if (const auto value = node->value<std::string>())
            return QString::fromStdString(*value);
    }
    return {};
}

QString sensorId(const Sensor &sensor) {
    if (sensor.chip == QLatin1String("@avg"))
        return QObject::tr("average");
    return sensor.chip + QLatin1Char('/') + sensor.input;
}

const QVector<QString> &sensorColors() {
    static const QVector<QString> colors = [] {
        QVector<QString> out;
        for (const std::string &color : sensorColorsList())
            out.push_back(qs(color));
        return out;
    }();
    return colors;
}

QPushButton *iconButton(const QString &iconName, const QString &text, const QString &tooltip) {
    auto *button = new QPushButton;
    const QIcon icon = QIcon::fromTheme(iconName);
    if (icon.isNull())
        button->setText(text);
    else
        button->setIcon(icon);
    button->setToolTip(tooltip);
    button->setAccessibleName(text);
    return button;
}

/// The sensors list editor. When `temp.sensor` is absent/empty the panel shows
/// the auto-detected defaults; those are shown here as a view model and only
/// materialised into the document once a row is actually edited, so merely
/// opening the page does not pin this machine's hwmon names.
class SensorsDetail : public QWidget {
public:
    SensorsDetail(PrefsWindow *window, int index)
        : m_window(window) {
        auto *outer = new QVBoxLayout(this);
        outer->setContentsMargins(12, 12, 12, 12);
        outer->setSpacing(8);

        auto *form = new QFormLayout;
        form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        outer->addLayout(form);

        addIntervalRow(window, form, index);
        addShowLabelRow(window, form, index);
        addGraphRows(window, form, index, true);
        addGraphScaleRows(window, form, index, QStringLiteral("sensors"));
        addTextFormatRow(window, form, index, QStringLiteral("sensors"));
        addAlertRows(window, form, index, QStringLiteral("sensors"));

        auto *note = new QLabel(
            tr("Add sensors (or an 'average' row) from the dropdown; reorder/label/colour each. "
               "Empty = auto-detect."));
        note->setWordWrap(true);
        outer->addWidget(note);

        m_rowsBox = new QWidget;
        m_rowsLayout = new QVBoxLayout(m_rowsBox);
        m_rowsLayout->setContentsMargins(0, 0, 0, 0);
        m_rowsLayout->setSpacing(2);
        outer->addWidget(m_rowsBox);

        auto *addRow = new QHBoxLayout;
        m_add = new QComboBox;
        m_add->addItem(tr("average (of temps)"), -1);
        const auto discovered = discoveredSensorsList();
        for (int i = 0; i < static_cast<int>(discovered.size()); ++i) {
            const DiscoveredSensor &sensor = discovered[static_cast<std::size_t>(i)];
            const QString kind = qs(sensor.kind);
            const QString value = kind == QLatin1String("fan")
                                      ? tr("%1 rpm").arg(sensor.value, 0, 'f', 0)
                                      : kind == QLatin1String("voltage")
                                            ? tr("%1 V").arg(sensor.value, 0, 'f', 2)
                                            : tr("%1°").arg(sensor.value, 0, 'f', 0);
            const QString label = qs(sensor.label);
            const QString id = qs(sensor.chip) + QLatin1Char('/') + qs(sensor.input);
            m_add->addItem(label.isEmpty() ? tr("%1 (%2)").arg(id, value)
                                           : tr("%1 %2 (%3)").arg(id, label, value),
                           i);
            m_discovered.push_back(sensor);
        }
        auto *add = new QPushButton(tr("Add"));
        auto *reset = new QPushButton(tr("Reset to defaults"));

        addRow->addWidget(m_add, 1);
        addRow->addWidget(add);
        addRow->addWidget(reset);
        outer->addLayout(addRow);
        outer->addStretch(1);

        connect(add, &QPushButton::clicked, this, [this] { addSensor(); });
        connect(reset, &QPushButton::clicked, this, [this] {
            m_rows.clear();
            for (const SensorRow &row : defaultSensorRows())
                m_rows.push_back({qs(row.chip), qs(row.input), qs(row.label), qs(row.color),
                                  row.fanMax});
            writeRows();
            rebuildRows();
        });

        loadRows();
        rebuildRows();
    }

private:
    void loadRows() {
        m_rows.clear();
        if (const toml::array *array = m_window->doc().getArray("temp.sensor")) {
            for (const toml::node &node : *array) {
                const toml::table *table = node.as_table();
                if (!table)
                    continue;
                Sensor sensor;
                sensor.chip = tableString(*table, "chip");
                sensor.input = tableString(*table, "input");
                sensor.label = tableString(*table, "label");
                sensor.color = tableString(*table, "color");
                if (const toml::node *fanMax = table->get("fan_max")) {
                    if (const auto value = fanMax->value<double>())
                        sensor.fanMax = *value;
                    else if (const auto value = fanMax->value<int64_t>())
                        sensor.fanMax = static_cast<double>(*value);
                }
                if (!sensor.chip.isEmpty())
                    m_rows.push_back(sensor);
            }
        }
        if (m_rows.isEmpty()) {
            for (const SensorRow &row : defaultSensorRows())
                m_rows.push_back({qs(row.chip), qs(row.input), qs(row.label), qs(row.color),
                                  row.fanMax});
        }
    }

    void writeRows() {
        toml::array *array = m_window->doc().ensureArray("temp.sensor");
        array->clear();
        for (const Sensor &sensor : m_rows) {
            toml::table table;
            table.insert("chip", sensor.chip.toStdString());
            table.insert("input", sensor.input.toStdString());
            if (!sensor.label.isEmpty())
                table.insert("label", sensor.label.toStdString());
            if (!sensor.color.isEmpty())
                table.insert("color", sensor.color.toStdString());
            if (sensor.fanMax > 0.0)
                table.insert("fan_max", sensor.fanMax);
            array->push_back(std::move(table));
        }
        m_window->markDirty(QStringLiteral("temp.sensor"));
    }

    void rebuildRows() {
        while (QLayoutItem *item = m_rowsLayout->takeAt(0)) {
            if (QWidget *widget = item->widget())
                delete widget;
            delete item;
        }

        for (int i = 0; i < m_rows.size(); ++i)
            m_rowsLayout->addWidget(buildRow(i));
    }

    QWidget *buildRow(int index) {
        const Sensor &sensor = m_rows[index];
        auto *row = new QWidget;
        auto *layout = new QHBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(6);

        auto *id = new QLabel(sensorId(sensor));
        id->setMinimumWidth(130);
        id->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(id);

        auto *label = new QLineEdit(sensor.label);
        label->setPlaceholderText(tr("label"));
        label->setFixedWidth(90);
        layout->addWidget(label);

        auto *swatch = new ColorSwatch(QColor(sensor.color.isEmpty()
                                                  ? sensorColors()[index % sensorColors().size()]
                                                  : sensor.color));
        layout->addWidget(swatch);

        QSpinBox *fanMax = nullptr;
        if (sensor.input.startsWith(QLatin1String("fan"))) {
            fanMax = new QSpinBox;
            fanMax->setRange(500, 8000);
            fanMax->setSingleStep(100);
            fanMax->setSuffix(tr(" rpm"));
            fanMax->setValue(sensor.fanMax > 0.0 ? static_cast<int>(sensor.fanMax) : 3000);
            fanMax->setToolTip(tr("Fan RPM mapped to a full bar"));
            layout->addWidget(fanMax);
        }

        layout->addStretch(1);

        auto *up = iconButton(QStringLiteral("go-up"), tr("Up"), tr("Move up"));
        auto *down = iconButton(QStringLiteral("go-down"), tr("Down"), tr("Move down"));
        auto *remove = iconButton(QStringLiteral("edit-delete"), tr("Remove"), tr("Remove sensor"));
        up->setEnabled(index > 0);
        down->setEnabled(index + 1 < m_rows.size());
        layout->addWidget(up);
        layout->addWidget(down);
        layout->addWidget(remove);

        connect(label, &QLineEdit::editingFinished, row, [this, index, label] {
            m_rows[index].label = label->text();
            writeRows();
        });
        connect(swatch, &ColorSwatch::picked, row, [this, index, swatch](const QColor &color) {
            const QColor chosen = QColorDialog::getColor(color, swatch, tr("Sensor colour"));
            if (!chosen.isValid())
                return;
            swatch->setColor(chosen);
            m_rows[index].color = chosen.name(QColor::HexRgb);
            writeRows();
        });
        if (fanMax) {
            connect(fanMax, &QSpinBox::valueChanged, row, [this, index](int value) {
                m_rows[index].fanMax = value;
                writeRows();
            });
        }
        connect(up, &QPushButton::clicked, row, [this, index] { moveRow(index, index - 1); });
        connect(down, &QPushButton::clicked, row, [this, index] { moveRow(index, index + 1); });
        connect(remove, &QPushButton::clicked, row, [this, index] {
            m_rows.removeAt(index);
            writeRows();
            rebuildRows();
        });

        return row;
    }

    void moveRow(int from, int to) {
        if (from < 0 || to < 0 || from >= m_rows.size() || to >= m_rows.size())
            return;
        m_rows.swapItemsAt(from, to);
        writeRows();
        rebuildRows();
    }

    void addSensor() {
        const int selected = m_add->currentData().toInt();
        Sensor sensor;
        if (selected < 0) {
            const SensorRow row = averageSensorRow();
            sensor = {qs(row.chip), qs(row.input), qs(row.label), qs(row.color), row.fanMax};
        } else if (selected < m_discovered.size()) {
            const DiscoveredSensor &found = m_discovered[static_cast<std::size_t>(selected)];
            sensor.chip = qs(found.chip);
            sensor.input = qs(found.input);
            sensor.label = qs(found.label);
            const auto &colors = sensorColors();
            sensor.color = colors[m_rows.size() % colors.size()];
        } else {
            return;
        }
        m_rows.push_back(sensor);
        writeRows();
        rebuildRows();
    }

    PrefsWindow *m_window;
    QVector<Sensor> m_rows;
    QVector<DiscoveredSensor> m_discovered;
    QVBoxLayout *m_rowsLayout = nullptr;
    QWidget *m_rowsBox = nullptr;
    QComboBox *m_add = nullptr;
};

} // namespace

QWidget *buildSensorsDetail(PrefsWindow *window, int index) {
    return new SensorsDetail(window, index);
}

} // namespace xerotop
