#include "panel.h"

#include <algorithm>
#include <iostream>

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "header_panel.h"
#include "info_panels.h"
#include "metric_panels.h"
#include "panel_kinds.h"
#include "system_panels.h"

namespace xerotop {
namespace {

Panel placeholderPanel(const PanelConfig &config) {
    auto *box = new QWidget;
    box->setProperty("role", "panel");
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(4, 0, 4, 0);
    layout->setSpacing(2);

    QString name = QString::fromStdString(config.kind);
    if (const PanelKind *kind = panelKind(config.kind))
        name = QString::fromStdString(std::string(kind->label));

    auto *row = new QWidget;
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(4);

    auto *label = new QLabel(name);
    label->setProperty("role", "label");
    label->setTextFormat(Qt::PlainText);
    auto *value = new QLabel(QStringLiteral("--"));
    value->setProperty("role", "value");
    value->setTextFormat(Qt::PlainText);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    rowLayout->addWidget(label, 1);
    rowLayout->addWidget(value);
    layout->addWidget(row);

    Panel panel;
    panel.widget = box;
    panel.interval = std::max(0.1, config.interval);
    panel.update = [] {};
    return panel;
}

} // namespace

std::optional<Panel> buildPanel(const PanelConfig &config, const PanelContext &context) {
    std::optional<Panel> panel;
    if (config.kind == "header" || config.kind == "clock") {
        panel = buildHeaderPanel(config, context);
    } else if (auto metric = buildMetricPanel(config, context)) {
        panel = std::move(*metric);
    } else if (auto info = buildInfoPanel(config, context)) {
        panel = std::move(*info);
    } else if (auto system = buildSystemPanel(config, context)) {
        panel = std::move(*system);
    } else {
        if (!panelKind(config.kind) && config.kind != "wx") {
            std::cerr << "xerotop-qt: unknown panel type '" << config.kind << "', skipping\n";
            return std::nullopt;
        }
        panel = placeholderPanel(config);
    }

    if (panel && !panel->refreshInterval) {
        panel->refreshInterval = [](const PanelConfig &cfg) -> std::optional<double> {
            return std::max(0.1, cfg.interval);
        };
    }
    return panel;
}

} // namespace xerotop
