#include "system_panels.h"

#include <algorithm>
#include <functional>
#include <utility>

#include <QAction>
#include <QBoxLayout>
#include <QFontMetrics>
#include <QGridLayout>
#include <QIcon>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QToolButton>

#include "panel_util.h"
#include "platform/icons.h"
#include "platform/taskbar.h"
#include "platform/tray.h"

namespace xerotop {
namespace {

/// A tool button that forwards right-press before Qt turns it into a context
/// menu. The context menu policy is disabled on the button by the caller.
class TaskButton : public QToolButton {
public:
    std::function<void()> onRightClick;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::RightButton && onRightClick) {
            onRightClick();
            event->accept();
            return;
        }
        QToolButton::mousePressEvent(event);
    }
};

class TrayButton : public QToolButton {
public:
    std::function<void(const QPoint &)> onRightClick;

protected:
    void mousePressEvent(QMouseEvent *event) override {
        if (event->button() == Qt::RightButton && onRightClick) {
            onRightClick(mapToGlobal(event->position().toPoint()));
            event->accept();
            return;
        }
        QToolButton::mousePressEvent(event);
    }
};

void clearLayout(QLayout *layout) {
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            widget->deleteLater();
        delete item;
    }
}

QString windowLabel(const Toplevel &toplevel) {
    return toplevel.title.isEmpty() ? toplevel.appId : toplevel.title;
}

QString shortAppId(const QString &appId) {
    const QString tail = appId.section(QLatin1Char('.'), -1);
    return tail.isEmpty() ? appId : tail;
}

int clampColumns(int columns) { return std::max(1, columns); }

/// FlowBox-equivalent packing: each line runs along the bar's short axis, so a
/// horizontal bar fills `columns` rows then extends along its length (and a
/// vertical bar fills `columns` columns then extends down).
void placeInGrid(QGridLayout *grid, QWidget *widget, int index, bool horizontal, int columns) {
    const int row = horizontal ? index % columns : index / columns;
    const int col = horizontal ? index / columns : index % columns;
    grid->addWidget(widget, row, col, Qt::AlignLeft | Qt::AlignVCenter);
}

void populateMenu(QMenu *menu, TrayHost *host, const TrayItem &item,
                  const QVector<TrayMenuEntry> &entries) {
    for (const TrayMenuEntry &entry : entries) {
        if (entry.separator) {
            menu->addSeparator();
            continue;
        }
        QString label = entry.label;
        label.replace(QLatin1Char('&'), QLatin1String("&&"));
        if (entry.children.isEmpty()) {
            QAction *action = menu->addAction(label);
            action->setEnabled(entry.enabled);
            const int id = entry.id;
            QObject::connect(action, &QAction::triggered, menu,
                             [host, item, id] { host->sendMenuClick(item, id); });
        } else {
            QMenu *submenu = menu->addMenu(label);
            submenu->setProperty("role", "ctx-menu");
            submenu->setEnabled(entry.enabled);
            populateMenu(submenu, host, item, entry.children);
        }
    }
}

/// Fetch the freshest layout (AboutToShow first, so lazily populated menus are
/// filled in) and pop the resulting cascading menu at `position`.
void openTrayMenu(TrayHost *host, QWidget *parent, const TrayItem &item,
                  const QPoint &position) {
    if (!host || !parent)
        return;
    host->sendAboutToShow(item, 0);
    QPointer<QWidget> guard(parent);
    host->requestMenu(item, 0, [host, guard, item, position](
                                    const QVector<TrayMenuEntry> &entries) {
        if (!guard)
            return;
        QVector<TrayMenuEntry> use = entries;
        if (use.isEmpty()) {
            if (const auto current = host->item(item.id))
                use = current->menu;
        }
        QMenu *menu = new QMenu(guard);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        menu->setProperty("role", "ctx-menu");
        populateMenu(menu, host, item, use);
        menu->popup(position);
    });
}

std::optional<Panel> buildTaskbarPanel(const PanelConfig &config, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *rootLayout = qobject_cast<QBoxLayout *>(root->layout());
    if (!rootLayout)
        return std::nullopt;
    const bool horizontal = context.horizontal;
    if (horizontal) {
        rootLayout->setDirection(QBoxLayout::LeftToRight);
        rootLayout->setSpacing(6);
    }

    if (config.showLabel) {
        auto *head = panelLabel(QStringLiteral("TASKS"), "label");
        head->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        rootLayout->addWidget(head);
    }

    const bool iconsOnly = config.iconsOnly;
    const int columns = clampColumns(config.columns.value_or(1));
    const int iconSize = std::max(1, config.iconSize.value_or(16));

    QWidget *container = new QWidget;
    QGridLayout *grid = nullptr;
    QBoxLayout *list = nullptr;
    if (iconsOnly) {
        grid = new QGridLayout(container);
        grid->setContentsMargins(0, 0, 0, 0);
        grid->setSpacing(2);
        grid->setSizeConstraint(QLayout::SetFixedSize);
    } else {
        list = new QBoxLayout(horizontal ? QBoxLayout::LeftToRight : QBoxLayout::TopToBottom,
                              container);
        list->setContentsMargins(0, 0, 0, 0);
        list->setSpacing(1);
    }
    rootLayout->addWidget(container, 1);

    TaskbarHost *host = context.taskbar;
    const auto render = [=](const QVector<Toplevel> &toplevels) {
        if (grid) {
            clearLayout(grid);
        } else if (list) {
            clearLayout(list);
        }

        int index = 0;
        for (const Toplevel &toplevel : toplevels) {
            auto *button = new TaskButton;
            button->setProperty("role", "task");
            button->setProperty("taskActive", toplevel.activated);
            button->setProperty("taskMin", toplevel.minimized);
            button->setAutoRaise(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setCursor(Qt::PointingHandCursor);
            button->setContextMenuPolicy(Qt::PreventContextMenu);
            button->setToolTip(windowLabel(toplevel));

            const QIcon icon = resolveAppIcon(toplevel.appId, iconSize);
            if (iconsOnly) {
                button->setToolButtonStyle(Qt::ToolButtonIconOnly);
                button->setIconSize(QSize(iconSize, iconSize));
                if (icon.isNull()) {
                    button->setToolButtonStyle(Qt::ToolButtonTextOnly);
                    button->setText(shortAppId(toplevel.appId));
                } else {
                    button->setIcon(icon);
                }
            } else {
                button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
                button->setIconSize(QSize(iconSize, iconSize));
                if (!icon.isNull())
                    button->setIcon(icon);
                button->setText(windowLabel(toplevel));
                if (horizontal) {
                    const QFontMetrics metrics(button->font());
                    button->setMaximumWidth(metrics.horizontalAdvance(QStringLiteral("M")) * 20 +
                                            iconSize + 14);
                } else {
                    button->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
                    button->setMinimumWidth(0);
                }
            }

            const quint64 id = toplevel.id;
            QObject::connect(button, &QToolButton::clicked, container,
                             [host, id] { host->activate(id); });
            button->onRightClick = [host, id] { host->toggleMinimize(id); };

            if (grid)
                placeInGrid(grid, button, index, horizontal, columns);
            else if (list)
                list->addWidget(button);
            ++index;
        }
        if (list)
            list->addStretch(1);
    };

    if (host) {
        QObject::connect(host, &TaskbarHost::toplevelsChanged, container, render);
        render(host->toplevels());
    }

    Panel panel;
    panel.widget = root;
    panel.interval = 3600.0; // the Wayland listener drives updates
    panel.update = [] {};
    panel.refreshInterval = [](const PanelConfig &) -> std::optional<double> {
        return std::nullopt;
    };
    return panel;
}

std::optional<Panel> buildTrayPanel(const PanelConfig &, const PanelContext &context) {
    QWidget *root = panelBox(context);
    auto *rootLayout = qobject_cast<QBoxLayout *>(root->layout());
    if (!rootLayout)
        return std::nullopt;

    const int columns = clampColumns(context.config.tray.columns);
    const int iconSize = std::max(1, context.config.tray.iconSize);
    const bool horizontal = context.horizontal;

    QWidget *container = new QWidget;
    auto *grid = new QGridLayout(container);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setSpacing(2);
    grid->setSizeConstraint(QLayout::SetFixedSize);
    rootLayout->addWidget(container);

    TrayHost *host = context.tray;
    const auto render = [=] {
        clearLayout(grid);
        if (!host)
            return;
        int index = 0;
        for (const TrayItem &item : host->items()) {
            auto *button = new TrayButton;
            button->setProperty("role", "tray-item");
            button->setAutoRaise(true);
            button->setFocusPolicy(Qt::NoFocus);
            button->setCursor(Qt::PointingHandCursor);
            button->setContextMenuPolicy(Qt::PreventContextMenu);
            button->setIcon(trayItemIcon(item.iconName, item.iconThemePath, item.pixmap,
                                         iconSize));
            button->setIconSize(QSize(iconSize, iconSize));
            button->setToolTip(item.title);

            const QString id = item.id;
            QObject::connect(button, &QToolButton::clicked, container, [host, id] {
                if (const auto current = host->item(id))
                    host->activate(*current);
            });
            if (!item.menuPath.isEmpty()) {
                button->onRightClick = [host, root, id](const QPoint &position) {
                    if (const auto current = host->item(id))
                        openTrayMenu(host, root, *current, position);
                };
            }

            placeInGrid(grid, button, index, horizontal, columns);
            ++index;
        }
    };

    if (host) {
        QObject::connect(host, &TrayHost::itemsChanged, container, render);
        render();
    }

    Panel panel;
    panel.widget = root;
    panel.interval = 3600.0; // the D-Bus watcher drives updates
    panel.update = [] {};
    panel.refreshInterval = [](const PanelConfig &) -> std::optional<double> {
        return std::nullopt;
    };
    return panel;
}

} // namespace

std::optional<Panel> buildSystemPanel(const PanelConfig &config,
                                      const PanelContext &context) {
    if (config.kind == "tasks")
        return buildTaskbarPanel(config, context);
    if (config.kind == "tray")
        return buildTrayPanel(config, context);
    return std::nullopt;
}

} // namespace xerotop
