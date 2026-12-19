#include "general.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QFont>
#include <QPair>
#include <QScreen>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QVBoxLayout>
#include <algorithm>
#include <QDialog>
#include <QDialogButtonBox>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QLabel>
#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>

#include "slider_row.h"
#include "bridge.h"
#include "prefs_window.h"
#include "settings_import.h"

namespace xerotop {
namespace {

QComboBox *makeCombo(const QList<QPair<QString, QString>> &items) {
    auto *combo = new QComboBox;
    for (const auto &[label, value] : items)
        combo->addItem(label, value);
    return combo;
}

void selectData(QComboBox *combo, const QString &value) {
    const int index = combo->findData(value);
    if (index >= 0)
        combo->setCurrentIndex(index);
}

void selectOrAppend(QComboBox *combo, const QString &value) {
    int index = combo->findData(value);
    if (index < 0) {
        combo->addItem(value, value);
        index = combo->count() - 1;
    }
    combo->setCurrentIndex(index);
}

} // namespace

GeneralPage::GeneralPage(PrefsWindow *window, QWidget *parent) : PrefsPage(window, parent) {
    auto *content = new QWidget;
    auto *form = new QFormLayout(content);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(12, 12, 12, 12);

    auto addSectionTitle = [form](const QString &text) {
        auto *label = new QLabel(text);
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        form->addRow(label);
    };

    m_edge = makeCombo({{tr("Left"), "left"},
                        {tr("Right"), "right"},
                        {tr("Top"), "top"},
                        {tr("Bottom"), "bottom"}});
    m_edge->setToolTip(
        tr("Docked edge. In free-floating mode this only picks the orientation:\n"
           "top/bottom = horizontal, left/right = vertical."));
    form->addRow(tr("Edge"), m_edge);

    m_floating = new QCheckBox(tr("Free floating (drag the bar to move it)"));
    m_floating->setObjectName(QStringLiteral("bar.floating"));
    form->addRow(QString(), m_floating);

    m_freeX = new QSpinBox;
    m_freeX->setObjectName(QStringLiteral("bar.x"));
    m_freeX->setRange(-20000, 20000);
    m_freeX->setSingleStep(10);
    m_freeX->setPrefix(tr("x "));
    m_freeX->setSuffix(tr(" px"));
    m_freeY = new QSpinBox;
    m_freeY->setObjectName(QStringLiteral("bar.y"));
    m_freeY->setRange(-20000, 20000);
    m_freeY->setSingleStep(10);
    m_freeY->setPrefix(tr("y "));
    m_freeY->setSuffix(tr(" px"));
    auto *position = new QWidget;
    auto *positionLayout = new QHBoxLayout(position);
    positionLayout->setContentsMargins(0, 0, 0, 0);
    positionLayout->addWidget(m_freeX);
    positionLayout->addWidget(m_freeY);
    positionLayout->addStretch(1);
    form->addRow(tr("Position"), position);

    m_reverse = new QCheckBox(tr("Reverse panel order"));
    form->addRow(QString(), m_reverse);

    m_thickness = new QSpinBox;
    m_thickness->setRange(20, 600);
    m_thickness->setSingleStep(2);
    m_thickness->setSuffix(tr(" px"));
    form->addRow(tr("Thickness"), m_thickness);

    m_lengthMode = makeCombo({{tr("Full edge"), "full"}, {tr("Fixed"), "fixed"}});
    m_lengthMode->setObjectName(QStringLiteral("bar.length_mode"));
    form->addRow(tr("Length"), m_lengthMode);

    m_lengthPx = new QSpinBox;
    m_lengthPx->setRange(40, 8000);
    m_lengthPx->setSingleStep(10);
    m_lengthPx->setValue(600); // what "Fixed" starts from until a length is chosen
    m_lengthPx->setObjectName(QStringLiteral("bar.length"));
    m_lengthPx->setSuffix(tr(" px"));
    form->addRow(tr("Length when fixed"), m_lengthPx);

    m_align = makeCombo({{tr("Start"), "start"},
                         {tr("Center"), "center"},
                         {tr("End"), "end"}});
    form->addRow(tr("Align when fixed"), m_align);

    m_monitor = new QComboBox;
    m_monitor->addItem(tr("Auto"), "auto");
    for (const QScreen *screen : QGuiApplication::screens())
        m_monitor->addItem(screen->name(), screen->name());
    form->addRow(tr("Monitor"), m_monitor);

    m_layer = makeCombo({{tr("Background"), "background"},
                         {tr("Bottom (windows over bar)"), "bottom"},
                         {tr("Top"), "top"},
                         {tr("Overlay"), "overlay"}});
    form->addRow(tr("Layer"), m_layer);

    addSectionTitle(tr("Bar appearance"));

    m_meter = new QSpinBox;
    m_meter->setRange(2, 40);
    m_meter->setSuffix(tr(" px"));
    m_meter->setToolTip(tr("Overrides the theme's meter height when set."));
    form->addRow(tr("Meter bar thickness"), m_meter);

    m_corner = new QSpinBox;
    m_corner->setRange(0, 30);
    m_corner->setSuffix(tr(" px"));
    form->addRow(tr("Corner radius"), m_corner);

    m_cornerMode = makeCombo({{tr("Uniform"), "uniform"},
                              {tr("Opposite edges"), "oppositeedges"},
                              {tr("Edge aware"), "edgeaware"}});
    m_cornerMode->setToolTip(
        tr("Uniform: all corners\n"
           "Opposite edges: both corners away from the docked edge\n"
           "Edge aware: only corners touching no screen edge"));
    form->addRow(tr("Corner mode"), m_cornerMode);

    m_opacity = new SliderRow(0.0, 1.0, 0.01, 2);
    form->addRow(tr("Opacity"), m_opacity);

    m_gamma = new SliderRow(0.5, 4.0, 0.1, 1);
    m_gamma->setToolTip(tr("Graph spikiness: 1.0 matches ewwii, higher sharpens peaks"));
    form->addRow(tr("Graph gamma"), m_gamma);

    addSectionTitle(tr("Monitoring defaults"));

    m_defaultGraphHeight = new QSpinBox;
    m_defaultGraphHeight->setRange(0, 200);
    m_defaultGraphHeight->setSpecialValueText(tr("Default (theme chart height)"));
    m_defaultGraphHeight->setSuffix(tr(" px"));
    m_defaultGraphHeight->setToolTip(tr("Default follows the active theme’s chart height. Set a value to override all standard charts."));
    form->addRow(tr("Default graph height"), m_defaultGraphHeight);

    m_defaultGraphWindow = new QDoubleSpinBox;
    m_defaultGraphWindow->setRange(0.0, 600.0);
    m_defaultGraphWindow->setSpecialValueText(tr("Default (automatic)"));
    m_defaultGraphWindow->setSingleStep(5.0);
    m_defaultGraphWindow->setDecimals(0);
    m_defaultGraphWindow->setSuffix(tr(" s"));
    m_defaultGraphWindow->setToolTip(tr("Default lets each graph choose its own history window."));
    form->addRow(tr("Default graph history"), m_defaultGraphWindow);

    m_defaultGraphWidth = new QSpinBox;
    m_defaultGraphWidth->setRange(16, 400);
    m_defaultGraphWidth->setSuffix(tr(" px"));
    m_defaultGraphWidth->setToolTip(tr("Default graph width for horizontal bars; a panel can override it."));
    form->addRow(tr("Default graph width (horizontal bars)"), m_defaultGraphWidth);

    addSectionTitle(tr("Graph scaling profiles (opt-in)"));

    m_followThemeCharts = makeCombo({{tr("Xerotop scaling"), QStringLiteral("off")},
                                     {tr("Follow theme profile"), QStringLiteral("on")}});
    m_followThemeCharts->setObjectName(QStringLiteral("bar.follow_theme_charts"));
    m_followThemeCharts->setToolTip(
        tr("When following a theme profile, themes that provide a graph scaling\n"
           "profile (GKrellM/krellix imports) can use it. Default uses Xerotop scaling."));
    form->addRow(tr("Graph scaling"), m_followThemeCharts);

    addSectionTitle(tr("Power and battery"));

    auto *smooth = new QWidget;
    auto *smoothLayout = new QHBoxLayout(smooth);
    smoothLayout->setContentsMargins(0, 0, 0, 0);
    auto *smoothLabel = new QLabel(tr("Smooth graph scroll"));
    smoothLayout->addWidget(smoothLabel);
    smoothLayout->addStretch(1);
    smoothLayout->addWidget(new QLabel(tr("on AC")));
    m_smoothAc = new QCheckBox;
    smoothLayout->addWidget(m_smoothAc);
    smoothLayout->addSpacing(12);
    smoothLayout->addWidget(new QLabel(tr("on battery")));
    m_smoothBattery = new QCheckBox;
    smoothLayout->addWidget(m_smoothBattery);
    form->addRow(smooth);

    m_multiplier = new QDoubleSpinBox;
    m_multiplier->setRange(1.0, 10.0);
    m_multiplier->setSingleStep(0.5);
    m_multiplier->setDecimals(1);
    m_multiplier->setPrefix(tr("x "));
    form->addRow(tr("On-battery interval"), m_multiplier);

    addSectionTitle(tr("Migrate settings"));
    {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        auto *importK = new QPushButton(tr("Import krellix settings…"));
        auto *importG = new QPushButton(tr("Import GKrellM config…"));
        row->addWidget(importK);
        row->addWidget(importG);
        row->addStretch(1);
        auto *wrap = new QWidget;
        wrap->setLayout(row);
        form->addRow(QString(), wrap);
        connect(importK, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("Import krellix settings"), QString(),
                tr("Krellix settings (settings.conf);;All files (*)"));
            if (path.isEmpty()) return;
            runSettingsImport(parseKrellixSettings(path.toStdString()));
        });
        connect(importG, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(
                this, tr("Import GKrellM user-config"), QString(),
                tr("GKrellM config (user-config*);;All files (*)"));
            if (path.isEmpty()) return;
            runSettingsImport(parseGkrellmUserConfig(path.toStdString()));
        });
    }

    addSectionTitle(tr("Desktop theme switching"));

    auto *note = new QLabel(
        tr("When the desktop colour scheme changes, switch to the light or dark theme below."));
    note->setWordWrap(true);
    form->addRow(note);

    m_autoTheme = new QCheckBox(tr("Follow desktop colour scheme"));
    form->addRow(QString(), m_autoTheme);

    m_light = new QComboBox;
    m_dark = new QComboBox;
    const auto names = themeNamesList();
    for (const std::string &name : names) {
        m_light->addItem(qs(name), qs(name));
        m_dark->addItem(qs(name), qs(name));
    }
    form->addRow(tr("Light theme"), m_light);
    form->addRow(tr("Dark theme"), m_dark);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);

    // ---- live edits -------------------------------------------------------
    connect(m_edge, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("bar.edge", m_edge->currentData().toString());
        changed(QStringLiteral("bar.edge"));
    });
    connect(m_floating, &QCheckBox::toggled, this, [this](bool on) {
        if (!loading()) {
            doc().setBool("bar.floating", on);
            changed(QStringLiteral("bar.floating"));
        }
        updateFloatingState();
    });
    connect(m_freeX, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("bar.x", value);
        changed(QStringLiteral("bar.x"));
    });
    connect(m_freeY, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("bar.y", value);
        changed(QStringLiteral("bar.y"));
    });
    connect(m_reverse, &QCheckBox::toggled, this, [this](bool on) {
        if (loading())
            return;
        doc().setBool("bar.reverse", on);
        changed(QStringLiteral("bar.reverse"));
    });
    connect(m_thickness, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("bar.thickness", value);
        changed(QStringLiteral("bar.thickness"));
    });
    connect(m_lengthMode, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        const bool fixed = m_lengthMode->currentData().toString() == QLatin1String("fixed");
        updateFloatingState();
        if (fixed)
            doc().setInt("bar.length", m_lengthPx->value());
        else
            doc().setString("bar.length", QStringLiteral("full"));
        changed(QStringLiteral("bar.length"));
    });
    connect(m_lengthPx, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        if (m_lengthMode->currentData().toString() != QLatin1String("fixed"))
            return;
        doc().setInt("bar.length", value);
        changed(QStringLiteral("bar.length"));
    });
    connect(m_align, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("bar.align", m_align->currentData().toString());
        changed(QStringLiteral("bar.align"));
    });
    connect(m_monitor, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("bar.monitor", m_monitor->currentData().toString());
        changed(QStringLiteral("bar.monitor"));
    });
    connect(m_layer, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("bar.layer", m_layer->currentData().toString());
        changed(QStringLiteral("bar.layer"));
    });
    connect(m_opacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        doc().setDouble("bar.opacity", value);
        changed(QStringLiteral("bar.opacity"));
    });
    connect(m_gamma, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        doc().setDouble("bar.graph_gamma", value);
        changed(QStringLiteral("bar.graph_gamma"));
    });
    connect(m_defaultGraphHeight, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) {
        if (loading()) return;
        if (value <= 0) doc().erase("graph_defaults.graph_height");
        else doc().setInt("graph_defaults.graph_height", value);
        changed(QStringLiteral("graph_defaults.graph_height"));
    });
    connect(m_defaultGraphWindow, qOverload<double>(&QDoubleSpinBox::valueChanged), this, [this](double value) {
        if (loading()) return;
        if (value <= 0.0) doc().erase("graph_defaults.graph_window");
        else doc().setDouble("graph_defaults.graph_window", value);
        changed(QStringLiteral("graph_defaults.graph_window"));
    });
    connect(m_defaultGraphWidth, qOverload<int>(&QSpinBox::valueChanged), this, [this](int value) {
        if (loading()) return;
        if (value == 80) doc().erase("graph_defaults.graph_width");
        else doc().setInt("graph_defaults.graph_width", value);
        changed(QStringLiteral("graph_defaults.graph_width"));
    });

    connect(m_followThemeCharts, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        const bool on = m_followThemeCharts->currentData().toString() == QLatin1String("on");
        if (on)
            doc().setBool("bar.follow_theme_charts", true);
        else
            doc().erase("bar.follow_theme_charts");
        changed(QStringLiteral("bar.follow_theme_charts"));
    });

    connect(m_meter, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("bar.meter_thickness", value);
        changed(QStringLiteral("bar.meter_thickness"));
    });
    connect(m_corner, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("bar.corner_radius", value);
        changed(QStringLiteral("bar.corner_radius"));
    });
    connect(m_cornerMode, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("bar.corner_mode", m_cornerMode->currentData().toString());
        changed(QStringLiteral("bar.corner_mode"));
    });
    connect(m_smoothAc, &QCheckBox::toggled, this, [this](bool on) {
        if (loading())
            return;
        doc().setBool("bar.smooth", on);
        changed(QStringLiteral("bar.smooth"));
    });
    connect(m_smoothBattery, &QCheckBox::toggled, this, [this](bool on) {
        if (loading())
            return;
        doc().setBool("bar.smooth_battery", on);
        changed(QStringLiteral("bar.smooth_battery"));
    });
    connect(m_multiplier, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (loading())
            return;
        doc().setDouble("power.battery_interval_multiplier", value);
        changed(QStringLiteral("power.battery_interval_multiplier"));
    });
    connect(m_autoTheme, &QCheckBox::toggled, this, [this](bool on) {
        if (loading())
            return;
        m_light->setEnabled(on);
        m_dark->setEnabled(on);
        doc().setBool("theme_switch.auto", on);
        changed(QStringLiteral("theme_switch.auto"));
    });
    connect(m_light, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("theme_switch.light", m_light->currentData().toString());
        changed(QStringLiteral("theme_switch.light"));
    });
    connect(m_dark, &QComboBox::currentIndexChanged, this, [this](int) {
        if (loading())
            return;
        doc().setString("theme_switch.dark", m_dark->currentData().toString());
        changed(QStringLiteral("theme_switch.dark"));
    });

    connect(m_window, &PrefsWindow::reloadRequested, this, [this] { reload(); });
    connect(m_window, &PrefsWindow::barKeysChanged, this, [this] { reload(); });
}

void GeneralPage::reload() {
    setLoading(true);
    const Document &document = doc();

    selectData(m_edge, document.getString("bar.edge", QStringLiteral("right")));
    m_floating->setChecked(document.getBool("bar.floating", false));
    m_freeX->setValue(static_cast<int>(document.getInt("bar.x", 0)));
    m_freeY->setValue(static_cast<int>(document.getInt("bar.y", 0)));
    m_reverse->setChecked(document.getBool("bar.reverse", false));
    m_thickness->setValue(static_cast<int>(document.getInt("bar.thickness", 150)));

    // `bar.length` is "full" or a pixel count; only the latter reads as an int.
    const int length = static_cast<int>(document.getInt("bar.length", 0));
    const bool fixed = length > 0;
    m_lengthMode->setCurrentIndex(fixed ? 1 : 0);
    if (fixed)
        m_lengthPx->setValue(length);
    selectData(m_align, document.getString("bar.align", QStringLiteral("center")));

    selectOrAppend(m_monitor, document.getString("bar.monitor", QStringLiteral("auto")));
    selectData(m_layer, document.getString("bar.layer", QStringLiteral("top")));
    m_opacity->setValue(document.getDouble("bar.opacity", 0.88));
    m_gamma->setValue(document.getDouble("bar.graph_gamma", 1.0));
    m_defaultGraphHeight->setValue(static_cast<int>(document.getInt("graph_defaults.graph_height", 0)));
    m_defaultGraphWindow->setValue(document.getDouble("graph_defaults.graph_window", 0.0));
    m_defaultGraphWidth->setValue(static_cast<int>(document.getInt("graph_defaults.graph_width", 80)));
    {
        const int idx = m_followThemeCharts->findData(document.getBool("bar.follow_theme_charts", false)
                                                          ? QStringLiteral("on")
                                                          : QStringLiteral("off"));
        m_followThemeCharts->setCurrentIndex(idx >= 0 ? idx : 0);
    }
    m_meter->setValue(static_cast<int>(document.getInt("bar.meter_thickness", 7)));
    m_corner->setValue(static_cast<int>(document.getInt("bar.corner_radius", 0)));
    selectData(m_cornerMode, document.getString("bar.corner_mode", QStringLiteral("uniform")));
    m_smoothAc->setChecked(document.getBool("bar.smooth", true));
    m_smoothBattery->setChecked(document.getBool("bar.smooth_battery", false));
    m_multiplier->setValue(document.getDouble("power.battery_interval_multiplier", 2.0));

    const bool autoTheme = document.getBool("theme_switch.auto", false);
    m_autoTheme->setChecked(autoTheme);
    selectData(m_light, document.getString("theme_switch.light", QStringLiteral("default")));
    selectData(m_dark, document.getString("theme_switch.dark", QStringLiteral("default")));
    m_light->setEnabled(autoTheme);
    m_dark->setEnabled(autoTheme);
    updateFloatingState();

    setLoading(false);
}


void GeneralPage::runSettingsImport(const SettingsImportPreview &preview) {
    if (!preview.ok) {
        m_window->setStatus(tr("Import failed: %1").arg(QString::fromStdString(preview.error)));
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle(tr("Import settings"));
    auto *layout = new QVBoxLayout(&dialog);
    layout->addWidget(new QLabel(tr("Source: %1").arg(QString::fromStdString(preview.source)), &dialog));

    auto *intro = new QLabel(tr("Choose which groups to apply. Nothing is written until Apply."), &dialog);
    intro->setWordWrap(true);
    layout->addWidget(intro);

    struct GroupRow { SettingsImportGroupKind kind; QCheckBox *box = nullptr; bool available = false; };
    std::vector<GroupRow> rows;
    for (const auto &g : preview.groups) {
        auto *box = new QCheckBox(QString::fromStdString(g.name), &dialog);
        const bool enabled = g.available;
        box->setEnabled(enabled);
        box->setChecked(enabled && g.defaultChecked);
        QString tip = QString::fromStdString(g.summary);
        for (const auto &n : g.notes) tip += QStringLiteral("\n- ") + QString::fromStdString(n);
        if (!g.available) tip += tr("\n(unavailable)");
        if (g.lossy) tip += tr("\nLossy: may replace/rebuild and drop panel comments.");
        box->setToolTip(tip);
        layout->addWidget(box);
        auto *detail = new QLabel(QString::fromStdString(g.summary), &dialog);
        detail->setWordWrap(true);
        detail->setIndent(20);
        layout->addWidget(detail);
        rows.push_back({g.kind, box, g.available});
    }

    if (!preview.skipped.empty()) {
        QStringList skipped;
        for (std::size_t i = 0; i < preview.skipped.size() && i < 40; ++i)
            skipped << QStringLiteral("• %1").arg(QString::fromStdString(preview.skipped[i]));
        if (preview.skipped.size() > 40)
            skipped << tr("• ... (%1 more)").arg(int(preview.skipped.size() - 40));
        auto *skipLabel = new QLabel(tr("Skipped / not imported:\n%1").arg(skipped.join(QLatin1Char('\n'))), &dialog);
        skipLabel->setWordWrap(true);
        layout->addWidget(skipLabel);
    }

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("Apply selected"));
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);

    if (dialog.exec() != QDialog::Accepted)
        return;

    bool applyPanelList = false, applyPlacement = false, applyIntervals = false,
         applyThresholds = false, applyChartGrids = false;
    for (const auto &row : rows) {
        const bool on = row.box && row.box->isChecked();
        switch (row.kind) {
        case SettingsImportGroupKind::PanelList: applyPanelList = on; break;
        case SettingsImportGroupKind::BarPlacement: applyPlacement = on; break;
        case SettingsImportGroupKind::Intervals: applyIntervals = on; break;
        case SettingsImportGroupKind::Thresholds: applyThresholds = on; break;
        case SettingsImportGroupKind::ChartScaling: applyChartGrids = on; break;
        }
    }

    auto r = applySettingsImport(m_window->doc(), preview, applyPanelList, applyPlacement,
                                 applyIntervals, applyThresholds, applyChartGrids);
    if (!r.ok) {
        m_window->setStatus(tr("Import failed: %1").arg(QString::fromStdString(r.error)));
        return;
    }

    if (applyPlacement) {
        for (const char *k : {"bar.thickness", "bar.floating", "bar.x", "bar.y"})
            m_window->markDirty(QString::fromLatin1(k));
    }
    if (applyIntervals || applyPanelList || applyThresholds || applyChartGrids)
        m_window->markDirty(QStringLiteral("panel"));

    QString status = tr("Imported settings (%1 group(s) applied, %2 skipped). Save/Apply to take effect.")
                         .arg(int(r.applied.size()))
                         .arg(int(r.skipped.size() + preview.skipped.size()));
    if (applyPanelList)
        status += tr(" Panel list replaced (full rebuild on Apply).");
    m_window->setStatus(status);
    reload();
}
void GeneralPage::updateFloatingState() {
    const bool floating = m_floating->isChecked();
    const bool fixed =
        m_lengthMode->currentData().toString() == QLatin1String("fixed");
    m_freeX->setEnabled(floating);
    m_freeY->setEnabled(floating);
    m_lengthMode->setEnabled(!floating);
    m_lengthPx->setEnabled(!floating && fixed);
    m_align->setEnabled(!floating && fixed);
}

} // namespace xerotop
