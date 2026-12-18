#include "panels.h"

#include <QFrame>
#include <QFont>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include "slider_row.h"
#include "bridge.h"
#include "detail.h"
#include "detail_helpers.h"
#include "prefs_window.h"

namespace xerotop {
namespace {

constexpr int kIndexRole = Qt::UserRole;

} // namespace

PanelsPage::PanelsPage(PrefsWindow *window, QWidget *parent) : PrefsPage(window, parent) {
    auto *intro = new QLabel(
        tr("Pick a panel on the left to configure it. Add / remove / reorder panels in the "
           "Layout tab."));
    intro->setWordWrap(true);

    m_list = new QListWidget;
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setAlternatingRowColors(true);
    m_list->setMinimumWidth(170);
    m_list->setMaximumWidth(320);

    m_scroll = new QScrollArea;
    m_scroll->setWidgetResizable(true);
    m_scroll->setFrameShape(QFrame::NoFrame);

    auto *placeholder = new QLabel(tr("No panel selected."));
    placeholder->setAlignment(Qt::AlignCenter);
    m_scroll->setWidget(placeholder);

    // The panel list used to be a fixed 170 px column, which left too little
    // room for the header slot rows. A splitter keeps the detail pane dominant
    // while still letting the user reclaim space for long panel names.
    auto *splitter = new QSplitter(Qt::Horizontal);
    splitter->setChildrenCollapsible(false);
    splitter->addWidget(m_list);
    splitter->addWidget(m_scroll);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 640});

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 12, 12, 12);
    layout->addWidget(intro);
    layout->addWidget(splitter, 1);

    connect(m_list, &QListWidget::currentRowChanged, this, [this](int) { rebuildDetail(); });
    connect(m_window, &PrefsWindow::reloadRequested, this, [this] { reload(); });
    connect(m_window, &PrefsWindow::configChanged, this, [this](const QString &path) {
        // Graph defaults/theme affect inherited "Default (...)" labels.
        if (path.startsWith(QStringLiteral("graph_defaults")) || path == QLatin1String("theme"))
            rebuildDetail();
    });
    connect(m_window, &PrefsWindow::barKeysChanged, this, [this] { rebuildDetail(); });

    reload();
}

QString PanelsPage::labelFor(const QString &kind) {
    if (m_labels.isEmpty()) {
        for (const PanelKindInfo &info : panelKindsList())
            m_labels.insert(qs(info.id), qs(info.label));
    }
    return m_labels.value(kind, kind);
}

void PanelsPage::reload() {
    // Keep the selected panel across a refresh (by its document index, not its
    // row number, because a Layout edit may have removed an earlier panel).
    int wanted = 0;
    if (QListWidgetItem *current = m_list->currentItem())
        wanted = current->data(kIndexRole).toInt();

    {
        const QSignalBlocker blocker(m_list);
        m_list->clear();

        if (const toml::array *panels = doc().getArray("panel")) {
            int index = 0;
            for (const toml::node &node : *panels) {
                Q_UNUSED(node)
                const QString kind = doc().getString(
                    panelPath(index, QStringLiteral("type")).toStdString());
                auto *item = new QListWidgetItem(
                    QStringLiteral("%1  %2").arg(index).arg(labelFor(kind)), m_list);
                item->setData(kIndexRole, index);
                item->setToolTip(tr("type = %1").arg(kind.isEmpty() ? tr("<missing>") : kind));
                ++index;
            }
        }
    }

    if (m_list->count() == 0) {
        if (QWidget *old = m_scroll->takeWidget())
            old->deleteLater();
        auto *placeholder = new QLabel(tr("No panels configured. Add one on the Layout tab."));
        placeholder->setAlignment(Qt::AlignCenter);
        m_scroll->setWidget(placeholder);
        return;
    }

    int row = 0;
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(kIndexRole).toInt() == wanted) {
            row = i;
            break;
        }
    }
    m_list->setCurrentRow(row);
    rebuildDetail();
}

void PanelsPage::rebuildDetail() {
    QListWidgetItem *item = m_list->currentItem();
    if (!item)
        return;
    const int index = item->data(kIndexRole).toInt();

    const QString kind =
        doc().getString(panelPath(index, QStringLiteral("type")).toStdString());

    // Wrap the form with a title so the pane says which panel it is editing.
    auto *content = new QWidget;
    auto *layout = new QVBoxLayout(content);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *title = new QLabel(tr("Panel %1 — %2").arg(index).arg(labelFor(kind)));
    title->setContentsMargins(12, 12, 12, 0);
    QFont font = title->font();
    font.setBold(true);
    font.setPointSizeF(font.pointSizeF() * 1.1);
    title->setFont(font);
    layout->addWidget(title);

    layout->addWidget(buildPanelDetail(m_window, index, content));
    layout->addStretch(1);

    if (QWidget *old = m_scroll->takeWidget())
        old->deleteLater();
    m_scroll->setWidget(content);
}

void PanelsPage::showEvent(QShowEvent *event) {
    PrefsPage::showEvent(event);
    // Layout edits happen on another tab; re-read the list when coming back.
    reload();
}

} // namespace xerotop
