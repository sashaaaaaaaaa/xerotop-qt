#pragma once

#include "page.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;

namespace xerotop {
struct SettingsImportPreview;

class SliderRow;

class GeneralPage : public PrefsPage {
    Q_OBJECT
public:
    explicit GeneralPage(PrefsWindow *window, QWidget *parent = nullptr);

    void reload() override;

private:
    /// Length/alignment only describe a docked bar; position only exists in
    /// free-floating mode.
    void updateFloatingState();
    void runSettingsImport(const struct SettingsImportPreview &preview);

    QComboBox *m_edge = nullptr;
    QCheckBox *m_floating = nullptr;
    QSpinBox *m_freeX = nullptr;
    QSpinBox *m_freeY = nullptr;
    QCheckBox *m_reverse = nullptr;
    QSpinBox *m_thickness = nullptr;
    QComboBox *m_lengthMode = nullptr;
    QSpinBox *m_lengthPx = nullptr;
    QComboBox *m_align = nullptr;
    QComboBox *m_monitor = nullptr;
    QComboBox *m_layer = nullptr;
    SliderRow *m_opacity = nullptr;
    SliderRow *m_gamma = nullptr;
    QComboBox *m_followThemeCharts = nullptr;
    QSpinBox *m_defaultGraphHeight = nullptr;
    QSpinBox *m_defaultGraphWidth = nullptr;
    QDoubleSpinBox *m_defaultGraphWindow = nullptr;
    QSpinBox *m_meter = nullptr;
    QSpinBox *m_corner = nullptr;
    QComboBox *m_cornerMode = nullptr;
    QCheckBox *m_smoothAc = nullptr;
    QCheckBox *m_smoothBattery = nullptr;
    QDoubleSpinBox *m_multiplier = nullptr;
    QCheckBox *m_autoTheme = nullptr;
    QComboBox *m_light = nullptr;
    QComboBox *m_dark = nullptr;
};

} // namespace xerotop
