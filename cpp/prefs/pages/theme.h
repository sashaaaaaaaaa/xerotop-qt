#pragma once

#include <QString>
#include <QWidget>

#include <string>
#include <vector>

#include "page.h"

class QComboBox;
class QCheckBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace xerotop {

class ColorSwatch;
class SliderRow;
struct ThemeImportResult;

/// Fonts, palette, graph background and theme selection. Palette edits change
/// the active theme document; a theme pick resolves a theme (flat file or pack)
/// and merges the panel-colour bundle it carries into the config.
class ThemePage : public PrefsPage {
    Q_OBJECT
public:
    explicit ThemePage(PrefsWindow *window, QWidget *parent = nullptr);

    void reload() override;

    /// Apply an importer's width hint only when the user accepted it. The
    /// message box stays in the import handlers so this decision is testable
    /// without a modal dialog.
    bool applyWidthHint(const ThemeImportResult &result, bool accepted);

private:
    struct MetricSpin {
        QSpinBox *spin = nullptr;
        std::string path;
        int fallback = 0;
    };

    void refreshNames();
    void rebuildVariantSelector(const QString &baseName, const QString &activeTheme);
    void chooseFont();
    void saveTheme(bool withPanels);
    void importKrellix();
    void importGkrellm();
    void deleteTheme();
    /// Ask about an imported width hint and return the status suffix to show.
    QString offerWidthHint(const ThemeImportResult &result);

    QComboBox *m_selector = nullptr;
    QComboBox *m_variantSelector = nullptr;
    QLabel *m_variantLabel = nullptr;
    QPushButton *m_deleteButton = nullptr;
    QLabel *m_author = nullptr;
    QLabel *m_font = nullptr;
    QPushButton *m_fontButton = nullptr;
    QSpinBox *m_small = nullptr;
    QSpinBox *m_normal = nullptr;
    QSpinBox *m_large = nullptr;
    QCheckBox *m_labelBold = nullptr;
    QCheckBox *m_valueBold = nullptr;
    ColorSwatch *m_clockColor = nullptr;
    QCheckBox *m_clockBold = nullptr;
    ColorSwatch *m_borderColor = nullptr;
    SliderRow *m_borderOpacity = nullptr;
    QGridLayout *m_grid = nullptr;
    std::vector<ColorSwatch *> m_swatches;
    SliderRow *m_graphOpacity = nullptr;
    QCheckBox *m_chartTextOverlay = nullptr;
    QComboBox *m_chartTextCorner = nullptr;
    ColorSwatch *m_chartText = nullptr;
    ColorSwatch *m_chartTextAlt = nullptr;
    QSpinBox *m_headingPosition = nullptr;
    QSpinBox *m_headingYoff = nullptr;
    std::vector<MetricSpin> m_metricSpins;
    ColorSwatch *m_gridColor = nullptr;
    SliderRow *m_gridOpacity = nullptr;
    QSpinBox *m_lineWidth = nullptr;
    SliderRow *m_fillOpacity = nullptr;
    QComboBox *m_meterStyle = nullptr;
    ColorSwatch *m_trackColor = nullptr;
    SliderRow *m_trackOpacity = nullptr;
    ColorSwatch *m_indicatorColor = nullptr;
    QLineEdit *m_name = nullptr;
    QLabel *m_surfaceNote = nullptr;
};

} // namespace xerotop
