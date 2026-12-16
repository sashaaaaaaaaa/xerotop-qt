#include "info_panels.h"

#include <algorithm>
#include <functional>

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QProcess>
#include <QVBoxLayout>

#include "metrics/mail_sampler.h"
#include "metrics/weather_sampler.h"
#include "panel_util.h"

namespace xerotop {
namespace {

constexpr int iconWidth = 24;
constexpr int narrowPanelWidth = 124;

int iconWidthFor(const Theme &theme) {
    return theme.metrics.iconWidth > 0 ? theme.metrics.iconWidth : iconWidth;
}

/// A plain row that runs a command on left-click.
class ClickRow : public QWidget {
public:
    std::function<void()> onClick;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::LeftButton && onClick) {
            onClick();
            event->accept();
            return;
        }
        QWidget::mousePressEvent(event);
    }
};

std::optional<Panel> buildMail(const PanelConfig &, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());

    auto *row = new ClickRow;
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(6);

    auto *icon = panelIcon(QStringLiteral("\uF003"), "mail-icon", context);
    icon->setFixedWidth(iconWidthFor(context.theme));
    icon->setAlignment(Qt::AlignCenter);
    auto *count = panelLabel(QStringLiteral("--"), "value");
    count->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    count->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    rowLayout->addWidget(icon);
    rowLayout->addWidget(count, 1);
    layout->addWidget(row);

    const auto liveConfig = context.currentConfig;
    row->onClick = [liveConfig] {
        const QString command = QString::fromStdString(liveConfig().mail.command);
        if (!command.isEmpty())
            QProcess::startDetached(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), command});
    };

    auto *sampler = new MailSampler(
        MailRequest{context.config.mail.dir, context.config.mail.intervalS}, root);
    QObject::connect(sampler, &MailSampler::countReady, root,
                     [root, icon, count](MailCount mail) {
                         root->setVisible(mail.present);
                         if (!mail.present)
                             return;
                         count->setText(QStringLiteral("%1/%2")
                                            .arg(mail.unread)
                                            .arg(mail.total));
                         if (mail.unread > 0) {
                             icon->setText(QStringLiteral("\uF0E0")); // filled envelope
                             const QString highlight =
                                 QStringLiteral("color:#ffbf4d;font-weight:bold;");
                             count->setStyleSheet(highlight);
                             icon->setStyleSheet(highlight);
                         } else {
                             icon->setText(QStringLiteral("\uF003")); // outline envelope
                             count->setStyleSheet(QString());
                             icon->setStyleSheet(QString());
                         }
                     });

    Panel panel;
    panel.widget = root;
    panel.interval = 3600.0; // the mail thread drives updates
    panel.update = [] {};
    panel.refreshInterval = [](const PanelConfig &) -> std::optional<double> {
        return std::nullopt;
    };
    panel.relayout = [root, horizontal = context.horizontal, icon, theme = &context.theme] {
        const bool narrow =
            !horizontal && root->width() > 0 && root->width() < narrowPanelWidth;
        const int wide = iconWidthFor(*theme);
        icon->setFixedWidth(narrow ? std::min(18, wide) : wide);
    };
    panel.mailConfigChanged = [sampler, liveConfig] {
        sampler->setRequest(
            MailRequest{liveConfig().mail.dir, liveConfig().mail.intervalS});
    };
    return panel;
}

std::optional<Panel> buildWeather(const PanelConfig &, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *layout = qobject_cast<QVBoxLayout *>(root->layout());

    auto *row = new QWidget;
    auto *rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    rowLayout->setSpacing(6);

    auto *icon = panelIcon(QStringLiteral("\uE30D"), "weather-icon", context);
    icon->setFixedWidth(iconWidthFor(context.theme));
    icon->setAlignment(Qt::AlignCenter);

    auto *condition = new ElidedLabel;
    condition->setProperty("role", "label");
    condition->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    condition->setMaximumWidth(
        condition->fontMetrics().horizontalAdvance(QStringLiteral("MMMMMMMMMMMM")));
    const bool showCondition = context.config.weather.showCondition;
    condition->setVisible(showCondition);

    auto *thermo = panelLabel(QStringLiteral("\uF2C9"), "value");
    thermo->setStyleSheet(QStringLiteral("color:#ff7366;"));
    auto *temp = panelLabel(QStringLiteral("--"), "value");

    auto *droplet = panelLabel(QStringLiteral("\uE373"), "value");
    droplet->setStyleSheet(QStringLiteral("color:#66ccff;"));
    auto *humidity = panelLabel(QString(), "value");

    auto *tempBox = new QWidget;
    auto *tempLayout = new QHBoxLayout(tempBox);
    tempLayout->setContentsMargins(0, 0, 0, 0);
    tempLayout->setSpacing(2);
    tempLayout->addWidget(thermo);
    tempLayout->addWidget(temp);

    auto *humidityBox = new QWidget;
    auto *humidityLayout = new QHBoxLayout(humidityBox);
    humidityLayout->setContentsMargins(0, 0, 0, 0);
    humidityLayout->setSpacing(2);
    humidityLayout->addWidget(droplet);
    humidityLayout->addWidget(humidity);

    rowLayout->addWidget(icon);
    rowLayout->addWidget(condition);
    rowLayout->addStretch(1);
    rowLayout->addWidget(tempBox);
    rowLayout->addWidget(humidityBox);
    layout->addWidget(row);

    auto *sampler = new WeatherSampler(
        WeatherRequest{QString::fromStdString(context.config.weather.location),
                       QString::fromStdString(context.config.weather.units),
                       context.config.weather.intervalMin},
        root);

    QObject::connect(
        sampler, &WeatherSampler::weatherReady, root,
        [root, icon, condition, droplet, humidity, temp](WeatherData weather) {
            if (weather.ok) {
                icon->setText(weather.icon);
                icon->setStyleSheet(QStringLiteral("color:%1;").arg(weather.iconColor));
                condition->setFullText(weather.cond);
                temp->setText(weather.temp);
                if (weather.humidity.isEmpty()) {
                    droplet->setText(QString());
                    humidity->setText(QString());
                } else {
                    droplet->setText(QStringLiteral("\uE373"));
                    humidity->setText(weather.humidity);
                }
                root->setToolTip(weather.report);
            } else {
                icon->setText(QStringLiteral("\uE374"));
                icon->setStyleSheet(QString());
                condition->setFullText(QString());
                droplet->setText(QString());
                humidity->setText(QString());
                temp->setText(QStringLiteral("--"));
                root->setToolTip(QStringLiteral("weather unavailable"));
            }
        });

    Panel panel;
    panel.widget = root;
    panel.interval = 3600.0; // the fetch timer drives updates
    panel.update = [] {};
    panel.refreshInterval = [](const PanelConfig &) -> std::optional<double> {
        return std::nullopt;
    };
    panel.relayout = [root, horizontal = context.horizontal, icon, condition, humidityBox,
                      showCondition, theme = &context.theme] {
        const bool narrow =
            !horizontal && root->width() > 0 && root->width() < narrowPanelWidth;
        const int wide = iconWidthFor(*theme);
        icon->setFixedWidth(narrow ? std::min(18, wide) : wide);
        // At 100 px thickness the icon + temperature + humidity cannot share a
        // row. Keep the icon and temperature; the condition/humidity are in the
        // tooltip and return when the bar widens.
        condition->setVisible(!narrow && showCondition);
        humidityBox->setVisible(!narrow);
    };
    return panel;
}

} // namespace

std::optional<Panel> buildInfoPanel(const PanelConfig &config, const PanelContext &context) {
    if (config.kind == "mail")
        return buildMail(config, context);
    if (config.kind == "weather" || config.kind == "wx")
        return buildWeather(config, context);
    return std::nullopt;
}

} // namespace xerotop
