#include "theme.h"

#include <QColorDialog>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFont>
#include <QFontDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStringList>
#include <QVBoxLayout>

#include <algorithm>
#include <vector>

#include <common/theme.h>

#include "slider_row.h"
#include "bridge.h"
#include "detail_helpers.h"
#include "gkrellm_import.h"
#include "prefs_window.h"
#include "theme_import.h"
#include "widgets.h"

namespace xerotop {
namespace {

struct VariantEntry {
    QString name;
    QString label;
};

QString variantLabelFor(const Theme &theme, const QString &name) {
    if (!theme.variantLabel.empty())
        return qs(theme.variantLabel);
    return name;
}

struct VariantInfo {
    QString base;
    QString label;
    bool isVariant = false;
};

VariantInfo variantInfoFor(const QString &name, const Theme &theme) {
    VariantInfo info;
    if (!theme.variantOf.empty()) {
        info.isVariant = true;
        info.base = qs(theme.variantOf);
        info.label = variantLabelFor(theme, name);
        return info;
    }
    // Backward compat for already-installed GKrellM alternatives that predate
    // variant metadata: gkrellmdefault-<n>.
    const QString prefix = QStringLiteral("gkrellmdefault-");
    if (name.startsWith(prefix)) {
        bool ok = false;
        const int idx = name.mid(prefix.size()).toInt(&ok);
        if (ok && idx > 0) {
            info.isVariant = true;
            info.base = QStringLiteral("gkrellmdefault");
            static const char *labels[] = {
                "Warm text", "Rose text", "Transparent charts",
                "Warm + transparent", "Rose + transparent"};
            const int li = idx - 1;
            info.label = (li >= 0 && li < 5) ? QString::fromUtf8(labels[li])
                                             : QObject::tr("Alternative %1").arg(idx);
            return info;
        }
    }
    return info;
}

QColor parseColor(const QString &value) {
    const QColor color(value.trimmed());
    return color.isValid() ? color : QColor(0x80, 0x80, 0x80);
}

} // namespace

// ---- ThemePage -------------------------------------------------------------

ThemePage::ThemePage(PrefsWindow *window, QWidget *parent) : PrefsPage(window, parent) {
    auto *content = new QWidget;
    auto *form = new QFormLayout(content);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setContentsMargins(12, 12, 12, 12);
    const Theme defaults;

    // ---- appearance metrics, chart and meter -----------------------------
    const auto addSection = [form](const QString &title) {
        auto *separator = new QFrame;
        separator->setFrameShape(QFrame::HLine);
        separator->setFrameShadow(QFrame::Sunken);
        form->addRow(separator);
        auto *heading = new QLabel(title);
        QFont font = heading->font();
        font.setBold(true);
        heading->setFont(font);
        form->addRow(heading);
    };


    m_selector = new QComboBox;
    m_selector->setToolTip(
        tr("Themes are palette + fonts; a theme made with \"Save + panel colours\"\n"
           "also restores sensor colours and header buttons."));
    m_deleteButton = new QPushButton(tr("Delete…"));
    m_deleteButton->setObjectName(QStringLiteral("theme.delete"));
    auto *selectorRow = new QWidget;
    auto *selectorLayout = new QHBoxLayout(selectorRow);
    selectorLayout->setContentsMargins(0, 0, 0, 0);
    selectorLayout->addWidget(m_selector, 1);
    selectorLayout->addWidget(m_deleteButton);
    form->addRow(tr("Theme"), selectorRow);

    m_variantLabel = new QLabel(tr("Variant"));
    m_variantSelector = new QComboBox;
    m_variantSelector->setObjectName(QStringLiteral("theme.variant"));
    m_variantSelector->setToolTip(tr("Variants are alternative versions of the selected theme."));
    form->addRow(m_variantLabel, m_variantSelector);

    m_surfaceNote = new QLabel(
        tr("This theme pack includes artwork (backgrounds, meters, frames or icons). "
           "Its artwork is used as-is; v1 has no asset editor."));
    m_surfaceNote->setWordWrap(true);
    m_surfaceNote->setVisible(false);
    form->addRow(m_surfaceNote);

    m_author = new QLabel;
    m_author->setObjectName(QStringLiteral("theme.author"));
    m_author->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_author->setWordWrap(true);
    m_author->setVisible(false);
    form->addRow(tr("Author"), m_author);

    auto *fontRow = new QWidget;
    auto *fontLayout = new QHBoxLayout(fontRow);
    fontLayout->setContentsMargins(0, 0, 0, 0);
    m_font = new QLabel;
    m_font->setTextInteractionFlags(Qt::TextSelectableByMouse);
    fontLayout->addWidget(m_font, 1);
    m_fontButton = new QPushButton(tr("Choose font…"));
    fontLayout->addWidget(m_fontButton);
    form->addRow(tr("Font family"), fontRow);

    auto *sizeNote = new QLabel(
        tr("Sizes below override the theme and persist across theme switches. "
           "Values start at the active theme's size."));
    sizeNote->setWordWrap(true);
    form->addRow(sizeNote);

    m_small = new QSpinBox;
    m_normal = new QSpinBox;
    m_large = new QSpinBox;
    for (QSpinBox *spin : {m_small, m_normal, m_large}) {
        spin->setRange(4, 96);
        spin->setSuffix(tr(" px"));
    }
    form->addRow(tr("Small (sub-values, date)"), m_small);
    form->addRow(tr("Normal (labels, values)"), m_normal);
    form->addRow(tr("Large (clock)"), m_large);

    m_clockColor = new ColorSwatch(parseColor(qs(defaults.label)));
    m_clockColor->setObjectName(QStringLiteral("theme.clock"));
    m_clockColor->setToolTip(tr("Clock time colour; unset follows the label colour."));
    form->addRow(tr("Clock colour"), m_clockColor);
    m_clockBold = new QCheckBox(tr("Bold"));
    m_clockBold->setObjectName(QStringLiteral("theme.clock_bold"));
    form->addRow(tr("Clock weight"), m_clockBold);

    m_labelBold = new QCheckBox(tr("Bold"));
    m_labelBold->setObjectName(QStringLiteral("theme.label_bold"));
    m_labelBold->setToolTip(tr("Bold the label role (krellix leaves labels normal)."));
    m_valueBold = new QCheckBox(tr("Bold"));
    m_valueBold->setObjectName(QStringLiteral("theme.value_bold"));
    m_valueBold->setToolTip(tr("Bold the value role (krellix bolds values)."));
    form->addRow(tr("Label weight"), m_labelBold);
    form->addRow(tr("Value weight"), m_valueBold);

    auto *separator = new QFrame;
    separator->setFrameShape(QFrame::HLine);
    separator->setFrameShadow(QFrame::Sunken);
    form->addRow(separator);

    // Two label/swatch pairs per row, as in the GTK prefs.
    auto *gridWidget = new QWidget;
    m_grid = new QGridLayout(gridWidget);
    m_grid->setContentsMargins(0, 0, 0, 0);
    m_grid->setHorizontalSpacing(10);
    m_grid->setVerticalSpacing(6);
    m_grid->setColumnStretch(1, 1);
    m_grid->setColumnStretch(3, 1);

    // The field list is fixed, so build the grid once and only refresh the
    // fill on reload. Re-creating swatches here would destroy the widget that
    // owns an open colour dialog when the bar reports a state change.
    const auto initialFields = themeColorFields();
    const int columns = 2;
    for (int i = 0; i < static_cast<int>(initialFields.size()); ++i) {
        const PrefsColorField &field = initialFields[static_cast<size_t>(i)];
        const QString key = qs(field.key);
        const QString label = qs(field.label);
        auto *swatch = new ColorSwatch(parseColor(QStringLiteral("#808080")));
        swatch->setAccessibleName(label);
        swatch->setToolTip(label);
        connect(swatch, &ColorSwatch::picked, this, [this, key, label](const QColor &current) {
            if (loading())
                return;
            const QColor chosen = QColorDialog::getColor(current, this, tr("Choose %1").arg(label));
            if (!chosen.isValid())
                return;
            m_window->themeDoc().setString(key.toStdString(), chosen.name());
            m_window->themeEdited();
        });

        auto *text = new QLabel(label);
        text->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_grid->addWidget(text, i / columns, (i % columns) * 2, Qt::AlignLeft);
        m_grid->addWidget(swatch, i / columns, (i % columns) * 2 + 1, Qt::AlignLeft);
        m_swatches.push_back(swatch);
    }

    form->addRow(gridWidget);

    m_graphOpacity = new SliderRow(0.0, 1.0, 0.01, 2);
    form->addRow(tr("Graph background opacity"), m_graphOpacity);

    addSection(tr("Chart readings and headings"));
    m_chartTextOverlay = new QCheckBox(tr("Draw readings over the graph by default"));
    m_chartTextOverlay->setObjectName(QStringLiteral("theme.chart_text_overlay"));
    m_chartTextOverlay->setToolTip(
        tr("Theme-wide default for supported charts. A panel-specific setting overrides it."));
    form->addRow(QString(), m_chartTextOverlay);

    m_chartTextCorner = addCombo(form, tr("Overlay reading corner"),
                                 overlayCornerItems(tr("Auto (historical)"), false), QString(),
                                 [this](const QString &value) {
                                     if (loading())
                                         return;
                                     if (value.isEmpty())
                                         m_window->themeDoc().erase("chart_text_corner");
                                     else
                                         m_window->themeDoc().setString("chart_text_corner", value);
                                     m_window->themeEdited();
                                 });
    m_chartTextCorner->setObjectName(QStringLiteral("theme.chart_text_corner"));
    m_chartTextCorner->setToolTip(
        tr("Default corner for readings drawn over a chart. Auto keeps each panel's "
           "historical placement; a panel's own setting overrides this."));

    m_chartText = new ColorSwatch(parseColor(qs(defaults.chartText.empty()
                                                    ? defaults.muted
                                                    : defaults.chartText)));
    m_chartText->setObjectName(QStringLiteral("theme.chart_text"));
    {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(m_chartText);
        auto *reset = new QPushButton(tr("Default"));
        reset->setToolTip(tr("Use the theme muted colour."));
        connect(reset, &QPushButton::clicked, this, [this] {
            if (loading()) return;
            m_window->themeDoc().erase("chart_text");
            m_window->themeEdited();
            reload();
        });
        row->addWidget(reset);
        row->addStretch(1);
        auto *wrap = new QWidget; wrap->setLayout(row);
        form->addRow(tr("Chart reading colour"), wrap);
    }
    m_chartTextAlt = new ColorSwatch(parseColor(qs(defaults.chartTextAlt.empty()
                                                       ? (defaults.chartText.empty()
                                                              ? defaults.muted
                                                              : defaults.chartText)
                                                       : defaults.chartTextAlt)));
    m_chartTextAlt->setObjectName(QStringLiteral("theme.chart_text_alt"));
    {
        auto *row = new QHBoxLayout;
        row->setContentsMargins(0, 0, 0, 0);
        row->addWidget(m_chartTextAlt);
        auto *reset = new QPushButton(tr("Default"));
        reset->setToolTip(tr("Use the chart reading colour."));
        connect(reset, &QPushButton::clicked, this, [this] {
            if (loading()) return;
            m_window->themeDoc().erase("chart_text_alt");
            m_window->themeEdited();
            reload();
        });
        row->addWidget(reset);
        row->addStretch(1);
        auto *wrap = new QWidget; wrap->setLayout(row);
        form->addRow(tr("Secondary chart reading colour"), wrap);
    }

    m_headingPosition = new QSpinBox;
    m_headingPosition->setRange(0, 100);
    m_headingPosition->setSuffix(tr("%"));
    m_headingPosition->setObjectName(QStringLiteral("theme.heading_position"));
    m_headingPosition->setToolTip(tr("0 = left aligned, 50 = centred, 100 = right aligned."));
    form->addRow(tr("Heading horizontal position"), m_headingPosition);

    m_headingYoff = new QSpinBox;
    m_headingYoff->setRange(0, 64);
    m_headingYoff->setSuffix(tr(" px"));
    m_headingYoff->setObjectName(QStringLiteral("theme.heading_yoff"));
    form->addRow(tr("Heading vertical offset"), m_headingYoff);

    const auto addMetric = [this, form](const QString &label, const char *path, int minimum,
                                        int maximum, int fallback, bool pixels,
                                        const QString &special = QString(),
                                        const QString &tip = QString()) {
        auto *spin = new QSpinBox;
        spin->setRange(minimum, maximum);
        spin->setObjectName(QStringLiteral("theme.") + qs(std::string(path)));
        if (pixels)
            spin->setSuffix(tr(" px"));
        if (!special.isEmpty())
            spin->setSpecialValueText(special);
        if (!tip.isEmpty())
            spin->setToolTip(tip);
        connect(spin, &QSpinBox::valueChanged, this, [this, path](int value) {
            if (loading())
                return;
            m_window->themeDoc().setInt(path, value);
            m_window->themeEdited();
        });
        form->addRow(label, spin);
        m_metricSpins.push_back({spin, std::string(path), fallback});
    };

    addSection(tr("Appearance metrics"));
    addMetric(tr("Panel padding"), "metrics.panel_padding", 0, 32,
              defaults.metrics.panelPadding, true);
    addMetric(tr("Panel spacing"), "metrics.panel_spacing", 0, 32,
              defaults.metrics.panelSpacing, true);
    addMetric(tr("Row spacing"), "metrics.row_spacing", 0, 64,
              defaults.metrics.rowSpacing, true);
    addMetric(tr("Meter height"), "metrics.meter_height", 0, 64,
              defaults.metrics.meterHeight, true, tr("use bar thickness"),
              tr("0 uses the bar's meter thickness."));
    addMetric(tr("Chart height"), "metrics.chart_height", 1, 512,
              defaults.metrics.chartHeight, true);
    addMetric(tr("Chart grid lines"), "metrics.chart_grid_lines", 0, 32,
              defaults.metrics.chartGridLines, false, tr("off"));
    addMetric(tr("Chart grid width"), "metrics.chart_grid_width", 1, 8,
              defaults.metrics.chartGridWidth, true);
    addMetric(tr("Icon width"), "metrics.icon_width", 0, 64, defaults.metrics.iconWidth, true,
              tr("auto"), tr("0 sizes icons from the label font."));
    addMetric(tr("Panel border"), "metrics.panel_border", 0, 16,
              defaults.metrics.panelBorder, true, tr("off"));
    m_borderColor = new ColorSwatch(parseColor(qs(defaults.muted)));
    m_borderColor->setObjectName(QStringLiteral("theme.panel_border_color"));
    m_borderColor->setToolTip(tr("Unset keeps the muted border at 50% opacity."));
    form->addRow(tr("Border colour"), m_borderColor);
    m_borderOpacity = new SliderRow(0.0, 1.0, 0.01, 2);
    m_borderOpacity->setObjectName(QStringLiteral("theme.panel_border_opacity"));
    m_borderOpacity->setToolTip(tr("Only used when a border colour is set."));
    form->addRow(tr("Border opacity"), m_borderOpacity);

    addSection(tr("Chart"));
    m_gridColor = new ColorSwatch(parseColor(qs(defaults.graph.gridColor)));
    m_gridColor->setObjectName(QStringLiteral("theme.graph.grid_color"));
    form->addRow(tr("Grid colour"), m_gridColor);
    m_gridOpacity = new SliderRow(0.0, 1.0, 0.01, 2);
    m_gridOpacity->setObjectName(QStringLiteral("theme.graph.grid_opacity"));
    form->addRow(tr("Grid opacity"), m_gridOpacity);
    m_lineWidth = new QSpinBox;
    m_lineWidth->setRange(1, 8);
    m_lineWidth->setSuffix(tr(" px"));
    m_lineWidth->setObjectName(QStringLiteral("theme.graph.line_width"));
    form->addRow(tr("Line width"), m_lineWidth);
    m_fillOpacity = new SliderRow(0.0, 1.0, 0.01, 2);
    m_fillOpacity->setObjectName(QStringLiteral("theme.graph.fill_opacity"));
    form->addRow(tr("Fill opacity"), m_fillOpacity);

    addSection(tr("Meter"));
    m_meterStyle = new QComboBox;
    m_meterStyle->setObjectName(QStringLiteral("theme.meter.style"));
    m_meterStyle->addItem(tr("Glossy"), QStringLiteral("glossy"));
    m_meterStyle->addItem(tr("Flat"), QStringLiteral("flat"));
    m_meterStyle->addItem(tr("Krell"), QStringLiteral("krell"));
    m_meterStyle->addItem(tr("Slider"), QStringLiteral("slider"));
    form->addRow(tr("Style"), m_meterStyle);
    m_trackColor = new ColorSwatch(parseColor(qs(defaults.meter.track)));
    m_trackColor->setObjectName(QStringLiteral("theme.meter.track"));
    form->addRow(tr("Track colour"), m_trackColor);
    m_trackOpacity = new SliderRow(0.0, 1.0, 0.01, 2);
    m_trackOpacity->setObjectName(QStringLiteral("theme.meter.track_opacity"));
    form->addRow(tr("Track opacity"), m_trackOpacity);
    m_indicatorColor = new ColorSwatch(parseColor(qs(defaults.green)));
    m_indicatorColor->setObjectName(QStringLiteral("theme.meter.indicator"));
    m_indicatorColor->setToolTip(tr("Leave untouched to follow the series colour."));
    form->addRow(tr("Indicator colour"), m_indicatorColor);

    auto *separator2 = new QFrame;
    separator2->setFrameShape(QFrame::HLine);
    separator2->setFrameShadow(QFrame::Sunken);
    form->addRow(separator2);

    auto *saveRow = new QWidget;
    auto *saveLayout = new QHBoxLayout(saveRow);
    saveLayout->setContentsMargins(0, 0, 0, 0);
    m_name = new QLineEdit;
    m_name->setPlaceholderText(tr("theme name"));
    m_name->setToolTip(tr("Letters, digits, '-' or '_'; \"default\" is reserved"));
    saveLayout->addWidget(m_name, 1);
    auto *saveButton = new QPushButton(tr("Save theme"));
    saveButton->setToolTip(tr("Write palette + fonts to themes/<name>.toml"));
    auto *savePanelsButton = new QPushButton(tr("Save + panel colours"));
    savePanelsButton->setToolTip(
        tr("Also bundle the current sensor colours and header buttons.\n"
           "Selecting this theme later overwrites the config's sensor colours\n"
           "and header buttons; distributable presets should use Save theme."));
    saveLayout->addWidget(saveButton);
    saveLayout->addWidget(savePanelsButton);
    form->addRow(tr("Save as"), saveRow);

    auto *importButton = new QPushButton(tr("Import krellix theme…"));
    importButton->setToolTip(
        tr("Copy a krellix theme directory (theme.json plus its artwork) into\n"
           "~/.config/xerotop-qt/themes as a native pack"));
    auto *importGkrellmButton = new QPushButton(tr("Import gkrellm theme…"));
    importGkrellmButton->setToolTip(
        tr("Copy a gkrellm theme directory (gkrellmrc plus its artwork) into\n"
           "~/.config/xerotop-qt/themes as a native pack"));
    auto *importRow = new QWidget;
    auto *importLayout = new QHBoxLayout(importRow);
    importLayout->setContentsMargins(0, 0, 0, 0);
    importLayout->addWidget(importButton);
    importLayout->addWidget(importGkrellmButton);
    form->addRow(tr("Import"), importRow);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(content);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(scroll);

    // ---- live edits -------------------------------------------------------
    connect(m_selector, &QComboBox::activated, this, [this](int index) {
        if (loading() || index < 0)
            return;
        const QString base = m_selector->itemData(index).toString();
        // Keep the current variant when switching bases only makes no sense;
        // selecting a base switches to that base's default/base theme.
        m_window->selectTheme(base);
    });
    connect(m_variantSelector, &QComboBox::activated, this, [this](int index) {
        if (loading() || index < 0)
            return;
        m_window->selectTheme(m_variantSelector->itemData(index).toString());
    });
    connect(m_fontButton, &QPushButton::clicked, this, &ThemePage::chooseFont);
    connect(m_small, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("font.small", value);
        changed(QStringLiteral("font.small"));
    });
    connect(m_normal, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("font.normal", value);
        changed(QStringLiteral("font.normal"));
    });
    connect(m_large, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        doc().setInt("font.large", value);
        changed(QStringLiteral("font.large"));
    });
    connect(m_graphOpacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        m_window->themeDoc().setDouble("graph_background_opacity", value);
        m_window->themeEdited();
    });
    connect(m_chartTextOverlay, &QCheckBox::toggled, this, [this](bool on) {
        if (loading())
            return;
        m_window->themeDoc().setBool("chart_text_overlay", on);
        m_window->themeEdited();
    });
    const auto bindThemeColor = [this](ColorSwatch *swatch, const char *path) {
        connect(swatch, &ColorSwatch::picked, this, [this, path](const QColor &current) {
            if (loading())
                return;
            const QColor chosen = QColorDialog::getColor(current, this, tr("Choose chart text colour"));
            if (!chosen.isValid())
                return;
            m_window->themeDoc().setString(path, chosen.name());
            m_window->themeEdited();
        });
    };
    bindThemeColor(m_chartText, "chart_text");
    bindThemeColor(m_chartTextAlt, "chart_text_alt");
    connect(m_headingPosition, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        m_window->themeDoc().setInt("heading_position", value);
        m_window->themeEdited();
    });
    connect(m_headingYoff, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        m_window->themeDoc().setInt("heading_yoff", value);
        m_window->themeEdited();
    });
    const auto bindThemeSwatch = [this](ColorSwatch *swatch, const char *path) {
        connect(swatch, &ColorSwatch::picked, this, [this, path](const QColor &current) {
            if (loading())
                return;
            const QColor chosen =
                QColorDialog::getColor(current, this, tr("Choose theme colour"));
            if (!chosen.isValid())
                return;
            m_window->themeDoc().setString(path, chosen.name());
            m_window->themeEdited();
        });
    };
    const auto bindThemeCheck = [this](QCheckBox *check, const char *path) {
        connect(check, &QCheckBox::toggled, this, [this, path](bool checked) {
            if (loading())
                return;
            m_window->themeDoc().setBool(path, checked);
            m_window->themeEdited();
        });
    };
    bindThemeCheck(m_labelBold, "label_bold");
    bindThemeCheck(m_valueBold, "value_bold");
    bindThemeSwatch(m_clockColor, "clock");
    bindThemeCheck(m_clockBold, "clock_bold");
    bindThemeSwatch(m_borderColor, "panel_border_color");
    connect(m_borderOpacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        m_window->themeDoc().setDouble("panel_border_opacity", value);
        m_window->themeEdited();
    });
    bindThemeSwatch(m_gridColor, "graph.grid_color");
    bindThemeSwatch(m_trackColor, "meter.track");
    bindThemeSwatch(m_indicatorColor, "meter.indicator");
    connect(m_gridOpacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        m_window->themeDoc().setDouble("graph.grid_opacity", value);
        m_window->themeEdited();
    });
    connect(m_lineWidth, &QSpinBox::valueChanged, this, [this](int value) {
        if (loading())
            return;
        m_window->themeDoc().setInt("graph.line_width", value);
        m_window->themeEdited();
    });
    connect(m_fillOpacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        m_window->themeDoc().setDouble("graph.fill_opacity", value);
        m_window->themeEdited();
    });
    connect(m_meterStyle, &QComboBox::activated, this, [this](int index) {
        if (loading() || index < 0)
            return;
        m_window->themeDoc().setString("meter.style", m_meterStyle->itemData(index).toString());
        m_window->themeEdited();
    });
    connect(m_trackOpacity, &SliderRow::valueChanged, this, [this](double value) {
        if (loading())
            return;
        m_window->themeDoc().setDouble("meter.track_opacity", value);
        m_window->themeEdited();
    });
    connect(saveButton, &QPushButton::clicked, this, [this] { saveTheme(false); });
    connect(savePanelsButton, &QPushButton::clicked, this, [this] { saveTheme(true); });
    connect(importButton, &QPushButton::clicked, this, &ThemePage::importKrellix);
    connect(importGkrellmButton, &QPushButton::clicked, this, &ThemePage::importGkrellm);
    connect(m_deleteButton, &QPushButton::clicked, this, &ThemePage::deleteTheme);

    connect(m_window, &PrefsWindow::reloadRequested, this, [this] { reload(); });
    connect(m_window, &PrefsWindow::barKeysChanged, this, [this] { reload(); });
}

void ThemePage::refreshNames() {
    const QString current = doc().getString("theme", QStringLiteral("default"));
    // If the active theme is a variant, show its base in the base selector.
    const Theme currentTheme = resolveTheme(current.toStdString());
    const VariantInfo currentInfo = variantInfoFor(current, currentTheme);
    const QString activeBase = currentInfo.isVariant ? currentInfo.base : current;

    QStringList bases;
    for (const std::string &name : themeNamesList()) {
        const QString qname = qs(name);
        const Theme t = (qname == current) ? currentTheme : resolveTheme(name);
        if (variantInfoFor(qname, t).isVariant)
            continue; // variants are shown in the variant selector
        if (!bases.contains(qname))
            bases.append(qname);
    }
    if (!bases.contains(activeBase))
        bases.append(activeBase);

    {
        const QSignalBlocker blocker(m_selector);
        bool same = m_selector->count() == bases.size();
        for (int i = 0; same && i < bases.size(); ++i)
            same = m_selector->itemData(i).toString() == bases[i];
        if (!same) {
            m_selector->clear();
            for (const QString &name : bases)
                m_selector->addItem(name, name);
        }
        if (const int index = m_selector->findData(activeBase); index >= 0)
            m_selector->setCurrentIndex(index);
    }

    rebuildVariantSelector(activeBase, current);
}

void ThemePage::rebuildVariantSelector(const QString &baseName, const QString &activeTheme) {
    std::vector<VariantEntry> variants;
    for (const std::string &name : themeNamesList()) {
        const QString qname = qs(name);
        const Theme t = resolveTheme(name);
        const VariantInfo info = variantInfoFor(qname, t);
        if (!info.isVariant || info.base != baseName)
            continue;
        variants.push_back({qname, info.label});
    }
    std::sort(variants.begin(), variants.end(), [](const VariantEntry &a, const VariantEntry &b) {
        return a.name < b.name;
    });

    const bool hasVariants = !variants.empty();
    m_variantLabel->setVisible(hasVariants);
    m_variantSelector->setVisible(hasVariants);

    const QSignalBlocker blocker(m_variantSelector);
    m_variantSelector->clear();
    m_variantSelector->addItem(tr("Base"), baseName);
    for (const auto &v : variants)
        m_variantSelector->addItem(v.label, v.name);

    QString want = baseName;
    for (const auto &v : variants) {
        if (v.name == activeTheme) {
            want = activeTheme;
            break;
        }
    }
    if (const int index = m_variantSelector->findData(want); index >= 0)
        m_variantSelector->setCurrentIndex(index);
}

void ThemePage::reload() {
    setLoading(true);

    refreshNames();

    const QString activeTheme = doc().getString("theme", QStringLiteral("default"));
    m_surfaceNote->setVisible(themeHasSurfaces(activeTheme.toStdString()));
    const QString author = m_window->themeDoc().getString("author");
    m_author->setText(author);
    m_author->setVisible(!author.isEmpty());

    // Only a copy in the user's themes directory can be removed; embedded
    // presets and system packs stay read-only.
    const std::filesystem::path userTheme =
        userThemePath(activeTheme.toStdString());
    m_deleteButton->setEnabled(!userTheme.empty());
    m_deleteButton->setToolTip(
        userTheme.empty()
            ? tr("Built-in and system themes cannot be deleted")
            : tr("Delete \"%1\" from the user themes directory").arg(activeTheme));

    const Document &theme = m_window->themeDoc();
    const Theme defaults;
    const QString family = theme.getString("font_family", QStringLiteral("FiraCode Nerd Font Mono"));
    m_font->setText(family);
    {
        // Preview the family on the label without changing the window font.
        QFont preview(family);
        preview.setFamilies({family, QStringLiteral("monospace")});
        preview.setPointSize(11);
        m_font->setFont(preview);
    }

    // A size spin shows the config override when one exists, else the theme's
    // default. Editing writes the override, which is what the GTK prefs did.
    m_small->setValue(static_cast<int>(
        doc().getInt("font.small", theme.getInt("font_small", 10))));
    m_normal->setValue(static_cast<int>(
        doc().getInt("font.normal", theme.getInt("font_normal", 12))));
    m_large->setValue(static_cast<int>(
        doc().getInt("font.large", theme.getInt("font_large", 18))));

    m_labelBold->setChecked(theme.getBool("label_bold", defaults.labelBold));
    m_valueBold->setChecked(theme.getBool("value_bold", defaults.valueBold));
    // An unset accent follows one of the theme's own colours; show that one.
    const QString themeLabel = theme.getString("label", qs(defaults.label));
    m_clockColor->setColor(parseColor(theme.getString("clock", themeLabel)));
    m_clockBold->setChecked(theme.getBool("clock_bold", defaults.clockBold));

    const auto fields = themeColorFields();
    for (int i = 0; i < static_cast<int>(fields.size()) && i < static_cast<int>(m_swatches.size());
         ++i) {
        const PrefsColorField &field = fields[static_cast<size_t>(i)];
        m_swatches[static_cast<size_t>(i)]->setColor(parseColor(theme.getString(
            qs(field.key).toStdString(), QStringLiteral("#808080"))));
    }

    m_graphOpacity->setValue(theme.getDouble("graph_background_opacity", 0.25));
    m_chartTextOverlay->setChecked(theme.getBool("chart_text_overlay", false));
    const QString chartCorner = theme.getString("chart_text_corner");
    const int chartCornerIndex = m_chartTextCorner->findData(chartCorner);
    m_chartTextCorner->setCurrentIndex(chartCornerIndex >= 0 ? chartCornerIndex : 0);
    QString chartText = theme.getString("chart_text");
    if (chartText.isEmpty())
        chartText = theme.getString("muted", qs(defaults.muted));
    QString chartTextAlt = theme.getString("chart_text_alt");
    if (chartTextAlt.isEmpty())
        chartTextAlt = chartText;
    m_chartText->setColor(parseColor(chartText));
    m_chartTextAlt->setColor(parseColor(chartTextAlt));
    m_headingPosition->setValue(static_cast<int>(
        theme.getInt("heading_position", defaults.headingPosition)));
    m_headingYoff->setValue(static_cast<int>(
        theme.getInt("heading_yoff", defaults.headingYoff)));

    for (const MetricSpin &metric : m_metricSpins) {
        metric.spin->setValue(
            static_cast<int>(theme.getInt(metric.path, metric.fallback)));
    }
    const QString themeMuted = theme.getString("muted", qs(defaults.muted));
    m_borderColor->setColor(parseColor(theme.getString("panel_border_color", themeMuted)));
    // Without a colour the border uses the historical muted-at-50% fallback.
    const bool borderColored = !theme.getString("panel_border_color").isEmpty();
    m_borderOpacity->setValue(
        theme.getDouble("panel_border_opacity", borderColored ? 1.0 : 0.5));

    m_gridColor->setColor(
        parseColor(theme.getString("graph.grid_color", qs(defaults.graph.gridColor))));
    m_gridOpacity->setValue(theme.getDouble("graph.grid_opacity", defaults.graph.gridOpacity));
    m_lineWidth->setValue(
        static_cast<int>(theme.getInt("graph.line_width", defaults.graph.lineWidth)));
    m_fillOpacity->setValue(theme.getDouble("graph.fill_opacity", defaults.graph.fillOpacity));

    const int styleIndex =
        m_meterStyle->findData(theme.getString("meter.style", QStringLiteral("glossy")));
    m_meterStyle->setCurrentIndex(styleIndex >= 0 ? styleIndex : 0);
    m_trackColor->setColor(parseColor(theme.getString("meter.track", qs(defaults.meter.track))));
    m_trackOpacity->setValue(
        theme.getDouble("meter.track_opacity", defaults.meter.trackOpacity));
    m_indicatorColor->setColor(parseColor(theme.getString(
        "meter.indicator", theme.getString("green", qs(defaults.green)))));

    setLoading(false);
}

void ThemePage::chooseFont() {
    bool ok = false;
    QFont initial(m_font->text());
    if (initial.pointSize() <= 0)
        initial.setPointSize(11);
    const QFont chosen = QFontDialog::getFont(&ok, initial, this, tr("Bar font"));
    if (!ok)
        return;
    m_window->themeDoc().setString("font_family", chosen.family());
    m_window->themeEdited();
    reload();
}

void ThemePage::saveTheme(bool withPanels) {
    const QString name = m_name->text().trimmed();
    if (name.isEmpty()) {
        m_window->setStatus(tr("Enter a name for the theme first"));
        m_name->setFocus();
        return;
    }

    const std::string sourceName = doc().getString("theme", QStringLiteral("default")).toStdString();
    const PrefsSaveResult result =
        withPanels
            ? saveThemeWithPanels(m_window->doc().text().toStdString(),
                                     m_window->themeDoc().text().toStdString(),
                                     name.toStdString(), sourceName)
            : saveThemeFile(name.toStdString(), m_window->themeDoc().text().toStdString(),
                            sourceName);
    if (!result.ok) {
        m_window->setStatus(tr("Save theme failed: %1").arg(qs(result.error)));
        return;
    }

    m_name->clear();
    // Making it active re-resolves the just-written file, so the window and the
    // bar share the bundle it may now carry.
    m_window->selectTheme(name);
    m_window->setStatus(tr("Theme saved to %1").arg(qs(qs(result.path))));
    reload();
}

void ThemePage::importKrellix() {
    const QString source = QFileDialog::getExistingDirectory(
        this, tr("Import krellix theme"), qs(krellixThemeRoot()),
        QFileDialog::ShowDirsOnly);
    if (source.isEmpty())
        return;

    // Suggest the krellix theme's own directory name (sanitized like any other
    // theme name) rather than silently deriving it.
    const QString suggested = qs(importedThemeName(source.toStdString()));
    bool ok = false;
    QString name = QInputDialog::getText(
        this, tr("Import krellix theme"),
        tr("Import \"%1\" as a theme named:").arg(QFileInfo(source).fileName()),
        QLineEdit::Normal, suggested, &ok);
    if (!ok)
        return;
    QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        m_window->setStatus(tr("Import cancelled: the theme name is empty"));
        return;
    }

    ThemeImportResult result =
        importKrellixTheme(source.toStdString(), trimmed.toStdString());
    if (result.nameTaken) {
        ok = false;
        const QString fallback = qs(result.name) + QStringLiteral("-import");
        name = QInputDialog::getText(
            this, tr("Import krellix theme"),
            tr("A theme named \"%1\" already exists. Choose another name:").arg(qs(result.name)),
            QLineEdit::Normal, fallback, &ok);
        if (!ok)
            return;
        trimmed = name.trimmed();
        if (trimmed.isEmpty()) {
            m_window->setStatus(tr("Import cancelled: the theme name is empty"));
            return;
        }
        result = importKrellixTheme(source.toStdString(), trimmed.toStdString());
    }
    if (!result.ok) {
        m_window->setStatus(tr("Import failed: %1").arg(qs(result.error)));
        return;
    }

    // Make the imported pack active so the bar shows the result immediately.
    m_window->selectTheme(qs(result.name));
    QString status = tr("Imported krellix theme as \"%1\"").arg(qs(result.name));
    if (!result.notes.empty())
        status += tr(" (not imported: %1)").arg(qs(result.notes));
    if (!result.caveats.empty())
        status += tr(" (note: %1)").arg(qs(result.caveats));
    m_window->setStatus(status);
    reload();
}

void ThemePage::importGkrellm() {
    const QString source = QFileDialog::getExistingDirectory(
        this, tr("Import gkrellm theme"), qs(gkrellmThemeRoot()),
        QFileDialog::ShowDirsOnly);
    if (source.isEmpty())
        return;

    // gkrellm theme directories are often named after the meta-theme, so the
    // sanitized source name is only a suggestion.
    const QString suggested = qs(importedGkrellmThemeName(source.toStdString()));
    bool ok = false;
    QString name = QInputDialog::getText(
        this, tr("Import gkrellm theme"),
        tr("Import \"%1\" as a theme named:").arg(QFileInfo(source).fileName()),
        QLineEdit::Normal, suggested, &ok);
    if (!ok)
        return;
    QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        m_window->setStatus(tr("Import cancelled: the theme name is empty"));
        return;
    }

    ThemeImportResult result =
        importGkrellmTheme(source.toStdString(), trimmed.toStdString());
    if (result.nameTaken) {
        ok = false;
        const QString fallback = qs(result.name) + QStringLiteral("-import");
        name = QInputDialog::getText(
            this, tr("Import gkrellm theme"),
            tr("A theme named \"%1\" already exists. Choose another name:").arg(qs(result.name)),
            QLineEdit::Normal, fallback, &ok);
        if (!ok)
            return;
        trimmed = name.trimmed();
        if (trimmed.isEmpty()) {
            m_window->setStatus(tr("Import cancelled: the theme name is empty"));
            return;
        }
        result = importGkrellmTheme(source.toStdString(), trimmed.toStdString());
    }
    if (!result.ok) {
        m_window->setStatus(tr("Import failed: %1").arg(qs(result.error)));
        return;
    }

    // Make the imported pack active so the bar shows the result immediately.
    m_window->selectTheme(qs(result.name));
    QString status;
    if (result.names.size() > 1) {
        QStringList names;
        for (const auto &n : result.names)
            names << qs(n);
        status = tr("Imported gkrellm theme as %1").arg(names.join(QStringLiteral(", ")));
    } else {
        status = tr("Imported gkrellm theme as \"%1\"").arg(qs(result.name));
    }
    if (!result.notes.empty())
        status += tr(" (not imported: %1)").arg(qs(result.notes));
    if (!result.caveats.empty())
        status += tr(" (note: %1)").arg(qs(result.caveats));

    status += offerWidthHint(result);

    m_window->setStatus(status);
    reload();
}

QString ThemePage::offerWidthHint(const ThemeImportResult &result) {
    if (!result.suggestedThickness)
        return {};
    QString question = tr("This theme is designed for about %1 px. Set the bar thickness?")
                           .arg(*result.suggestedThickness);
    if (!result.allowScaling)
        question += QStringLiteral("\n\n") +
                    tr("allow_scaling is false: the artwork does not scale to other widths.");
    QMessageBox box(this);
    box.setIcon(QMessageBox::Question);
    box.setWindowTitle(tr("Theme width"));
    box.setText(question);
    QPushButton *yes = box.addButton(QMessageBox::Yes);
    QPushButton *no = box.addButton(QMessageBox::No);
    box.setDefaultButton(no);
    box.exec();
    if (applyWidthHint(result, box.clickedButton() == yes))
        return tr(" (thickness set to %1 px)").arg(*result.suggestedThickness);
    return tr(" (bar thickness unchanged)");
}

bool ThemePage::applyWidthHint(const ThemeImportResult &result, bool accepted) {
    if (!accepted || !result.suggestedThickness || !m_window->live())
        return false;
    const int thickness = std::clamp(*result.suggestedThickness, 20, 600);
    m_window->doc().setInt("bar.thickness", thickness);
    m_window->markDirty(QStringLiteral("bar.thickness"));
    m_window->applyNow();
    return true;
}

void ThemePage::deleteTheme() {
    const QString name = doc().getString("theme", QStringLiteral("default"));
    const std::string themeName = name.toStdString();
    const std::filesystem::path path = userThemePath(themeName);
    if (path.empty()) {
        m_window->setStatus(tr("\"%1\" is built in and cannot be deleted").arg(name));
        return;
    }

    QMessageBox box(this);
    box.setIcon(QMessageBox::Warning);
    box.setWindowTitle(tr("Delete theme"));
    box.setText(tr("Delete the theme \"%1\"?").arg(name));
    box.setInformativeText(
        tr("This permanently removes %1 and cannot be undone.")
            .arg(qs(path.string())));
    QPushButton *confirm = box.addButton(tr("Delete"), QMessageBox::DestructiveRole);
    box.addButton(QMessageBox::Cancel);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if (box.clickedButton() != confirm)
        return;

    std::string error;
    if (!deleteUserTheme(themeName, &error)) {
        m_window->setStatus(tr("Delete failed: %1").arg(qs(error)));
        return;
    }

    // Re-select: the name may still resolve to a built-in or system copy the
    // user theme was shadowing; otherwise fall back to the built-in default so
    // the picker does not keep a missing entry.
    bool stillAvailable = false;
    for (const std::string &candidate : themeNamesList())
        stillAvailable = stillAvailable || candidate == themeName;
    m_window->selectTheme(stillAvailable ? name : QStringLiteral("default"));
    reload();
    m_window->setStatus(
        stillAvailable
            ? tr("Removed the user copy of \"%1\"; a built-in or system copy remains").arg(name)
            : tr("Deleted theme \"%1\"").arg(name));
}

} // namespace xerotop
