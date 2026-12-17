#include "alerts.h"

namespace xerotop {

AlertLevel evaluateAlert(double value, const PanelConfig &config) {
    const bool alarm = (config.alarmAbove && value >= *config.alarmAbove) ||
                       (config.alarmBelow && value <= *config.alarmBelow);
    if (alarm)
        return AlertLevel::Alarm;
    const bool warning = (config.warnAbove && value >= *config.warnAbove) ||
                         (config.warnBelow && value <= *config.warnBelow);
    return warning ? AlertLevel::Warning : AlertLevel::None;
}

} // namespace xerotop
