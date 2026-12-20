#include "prefs_window.h"

#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <algorithm>
#include <string>

#include "bar_controller.h"
#include "slider_row.h"
#include "bridge.h"
#include "config.h"
#include "pages/general.h"
#include "pages/layout.h"
#include "pages/page.h"
#include "pages/panels.h"
#include "pages/theme.h"
#include "theme.h"

namespace xerotop {
namespace {

QString stateConfigText(const BarController &controller) {
    return qs(toTomlText(controller.config()));
}

QString stateThemeText(const BarController &controller) {
    return qs(toTomlText(controller.theme()));
}

/// True when two config documents differ only in the bar's floating placement.
/// The bar persists that itself when it is dragged, so a prefs Save should
/// adopt the new file instead of asking whether to overwrite it.
bool placementOnlyChange(const QString &original, const QString &disk) {
    toml::table before;
    toml::table after;
    try {
        before = toml::parse(original.toStdString(), "original.toml");
        after = toml::parse(disk.toStdString(), "config.toml");
    } catch (const toml::parse_error &) {
        return false;
    }
    const auto strip = [](toml::table &table) {
        if (toml::node *bar = table.get("bar"); bar && bar->is_table()) {
            toml::table &values = *bar->as_table();
            values.erase("floating");
            values.erase("x");
            values.erase("y");
        }
    };
    strip(before);
    strip(after);
    return before == after;
}

} // namespace

PrefsWindow::PrefsWindow(BarController *controller, QWidget *parent)
    : QMainWindow(parent), m_controller(controller) {
    setWindowTitle(tr("xerotop-qt preferences"));
    m_defaults.parse(qs(defaultConfigText()));
    m_doc.setFallback(&m_defaults);

    m_timer.setSingleShot(true);
    m_timer.setInterval(16);
    connect(&m_timer, &QTimer::timeout, this, &PrefsWindow::applyNow);

    buildUi();
    load();

    connect(m_controller, &BarController::stateChanged, this, &PrefsWindow::handleState);

    addPage(new GeneralPage(this), tr("General"));
    addPage(new LayoutPage(this), tr("Layout"));
    addPage(new ThemePage(this), tr("Theme"));
    addPage(new PanelsPage(this), tr("Panels"));
    fitToContent();
}

void PrefsWindow::buildUi() {
    m_tabs = new QTabWidget(this);
    setCentralWidget(m_tabs);

    m_status = new QLabel(this);
    statusBar()->addWidget(m_status, 1);

    auto *apply = new QPushButton(tr("Apply"), this);
    apply->setToolTip(tr("Send the current settings to the running bar now"));
    auto *save = new QPushButton(tr("Save"), this);
    save->setToolTip(tr("Write config.toml (comments are preserved)"));

    connect(apply, &QPushButton::clicked, this, &PrefsWindow::applyNow);
    connect(save, &QPushButton::clicked, this, &PrefsWindow::save);
    statusBar()->addPermanentWidget(apply);
    statusBar()->addPermanentWidget(save);
}

void PrefsWindow::addPage(PrefsPage *page, const QString &title) {
    m_tabs->addTab(page, title);
    page->reload();
}

void PrefsWindow::fitToContent() {
    // Size to the General tab (the landing page). The longer tabs keep their
    // scroll areas rather than forcing a screen-filling window.
    int contentHeight = 0;
    int contentWidth = 0;
    if (QWidget *page = m_tabs->widget(0)) {
        auto *scroll = page->findChild<QScrollArea *>();
        if (scroll && scroll->widget()) {
            const QSize hint = scroll->widget()->sizeHint();
            contentHeight = hint.height();
            contentWidth = hint.width();
        }
    }

    QSize desired = sizeHint();
    if (contentHeight > 0) {
        const int chrome =
            m_tabs->tabBar()->sizeHint().height() + statusBar()->sizeHint().height();
        desired.setHeight(contentHeight + chrome + 8);
    }
    if (contentWidth > 0)
        desired.setWidth(std::max(desired.width(), contentWidth + 80));

    // Never open larger than the screen: a shorter window keeps the scroll
    // areas, and the user can still resize it afterwards.
    if (const QScreen *target = screen()) {
        const QRect available = target->availableGeometry();
        desired.setHeight(std::min(desired.height(), available.height() - 48));
        desired.setWidth(std::min(desired.width(), available.width() - 48));
    }
    resize(desired);
}

void PrefsWindow::load() {
    m_dirty.clear();
    m_themeDirty = false;

    const LoadedConfig loaded = readConfigText();
    m_originalText = qs(loaded.text);
    QString error;
    if (!m_doc.parse(m_originalText, &error)) {
        m_originalText = qs(loadConfigText());
        m_doc.parse(m_originalText);
        setStatus(tr("Config could not be parsed (%1); showing recovered values").arg(error));
    }
    m_loadedStamp = fileStamp();

    // Remember the configured theme separately: with `theme_switch.auto` on the
    // bar rewrites the active name on every light/dark flip, but Save should
    // still keep the name the user configured.
    m_themeKeyPresent = m_doc.table().get("theme") != nullptr;
    m_themeChosen = false;
    m_configuredTheme = m_doc.getString("theme", QStringLiteral("default"));

    m_rev = m_controller->revision();
    m_activeTheme = qs(m_controller->config().theme);
    setThemeText(stateThemeText(*m_controller));
    patchBarOwned(stateConfigText(*m_controller));
    setStatus(tr("Live: changes apply to the running bar"));
    if (loaded.salvaged)
        setStatus(tr("Recovered a config that did not parse; the original is in config.toml.bak"));
}

QString PrefsWindow::resolvedTheme() const {
    const QString name = m_doc.getString("theme", QStringLiteral("default"));
    return qs(resolveThemeToml(name.toStdString()));
}

QString PrefsWindow::applyConfigText() const {
    QString text = m_doc.text();
    if (!m_doc.getBool("theme_switch.auto", false) || m_activeTheme.isEmpty())
        return text;
    if (m_doc.getString("theme") == m_activeTheme)
        return text;

    // Applying the configured name would make the bar flip to the other mode's
    // palette until the portal sync runs; send the theme it is already using.
    Document copy;
    QString error;
    if (!copy.parse(text, &error))
        return text;
    copy.setString("theme", m_activeTheme);
    return copy.text();
}

QString PrefsWindow::saveConfigText() const {
    QString text = m_doc.text();
    if (!m_doc.getBool("theme_switch.auto", false))
        return text;

    Document copy;
    QString error;
    if (!copy.parse(text, &error))
        return text;
    if (m_themeKeyPresent || m_themeChosen)
        copy.setString("theme", m_configuredTheme);
    else
        copy.erase("theme");
    return copy.text();
}

void PrefsWindow::setThemeText(const QString &text) {
    m_themeText = text;
    QString error;
    if (!m_themeDoc.parse(text, &error))
        setStatus(tr("Theme could not be parsed (%1); using the bar's copy").arg(error));
}

QString PrefsWindow::fileStamp() const {
    const QFileInfo info(qs(configFilePath()));
    if (!info.exists())
        return {};
    return QStringLiteral("%1:%2").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
}

bool PrefsWindow::parseTable(const QString &text, toml::table *out) {
    try {
        *out = toml::parse(text.toStdString(), "bar-state.toml");
    } catch (const toml::parse_error &) {
        return false;
    }
    return true;
}

void PrefsWindow::patchBarOwned(const QString &barConfig) {
    toml::table bar;
    if (parseTable(barConfig, &bar))
        m_doc.mergeBarOwned(bar, m_dirty);
}

void PrefsWindow::handleState() {
    m_rev = m_controller->revision();
    m_activeTheme = qs(m_controller->config().theme);
    // A theme edit that has not been applied yet wins over the bar's copy.
    if (!m_themeDirty)
        setThemeText(stateThemeText(*m_controller));

    // The bar only announces changes to the keys it owns (theme, sensor,
    // header button); everything else in the document is the user's. Rebase
    // just those, so a sparse config.toml stays sparse instead of adopting the
    // bar's fully-expanded serialisation.
    patchBarOwned(stateConfigText(*m_controller));
    emit barKeysChanged();
    setStatus(m_dirty.isEmpty() ? tr("Updated from the bar")
                                : tr("Bar changed on its own; your edits were kept"));
}

void PrefsWindow::markDirty(const QString &path) {
    m_dirty.insert(path);
    scheduleApply();
    emit configChanged(path);
}

void PrefsWindow::themeEdited() {
    m_themeDirty = true;
    // Freezing the config's theme name keeps a concurrent auto switch from
    // pairing this palette with the bar's new theme name when it is applied.
    markDirty(QStringLiteral("theme"));
}

void PrefsWindow::selectTheme(const QString &name) {
    const ThemeSelection selection = ::xerotop::selectThemeBundle(name.toStdString());

    toml::table patch;
    if (!parseTable(qs(selection.patchToml), &patch)) {
        setStatus(tr("The theme's config patch could not be read"));
        return;
    }
    m_doc.merge(patch);

    // An explicit pick is what Save should keep, even while auto switching keeps
    // rewriting the active theme in the document.
    m_configuredTheme = name;
    m_themeChosen = true;
    m_activeTheme = name;

    setThemeText(qs(selection.themeToml));
    m_themeDirty = true;
    // The config's `theme` key is part of the patch. Marking it dirty keeps a
    // concurrent auto switch from overwriting the user's choice on rebase, and
    // schedules the apply.
    markDirty(QStringLiteral("theme"));
    emit barKeysChanged();
}

void PrefsWindow::scheduleApply() {
    if (live())
        m_timer.start();
}

void PrefsWindow::reloadFromBar() {
    if (!m_controller) {
        setStatus(tr("The bar is not available"));
        return;
    }
    handleState();
}

void PrefsWindow::applyNow() {
    m_timer.stop();

    if (!m_controller) {
        setStatus(tr("Bar not running: nothing to apply"));
        return;
    }

    // The theme document may have been edited since the last state update; send
    // its text rather than the stale copy the bar last reported.
    const QString themeText =
        m_themeDoc.text().isEmpty() ? m_themeText : m_themeDoc.text();

    // A stale rejection means the bar switched theme (or otherwise changed a
    // bar-owned key) while we were editing. Rebase those keys and retry once.
    for (int attempt = 0; attempt < 2; ++attempt) {
        Diagnostics configDiag;
        const std::string configText = applyConfigText().toStdString();
        Config config = parseConfigText(configText, &configDiag, true);
        if (!configDiag.ok()) {
            setStatus(tr("Apply failed: config: %1").arg(qs(configDiag.errors.front())));
            return;
        }

        Diagnostics themeDiag;
        Theme theme = parseThemeText(themeText.toStdString(), &themeDiag, true);
        if (!themeDiag.ok()) {
            setStatus(tr("Apply failed: theme: %1").arg(qs(themeDiag.errors.front())));
            return;
        }
        // A pack's relative image paths resolve against its directory, which is
        // not part of the serialized theme document.
        if (theme.assetDir.empty())
            theme.assetDir = resolveTheme(config.theme).assetDir;

        // Compare against the controller's live state, not the config we are
        // about to send: the latter already contains the edited placement.
        const BarConfig beforePlacement = m_controller->config().bar;
        const ApplyResult result =
            m_controller->apply(std::move(config), std::move(theme), m_rev);
        if (result.ok) {
            m_rev = result.revision;
            m_themeText = themeText;
            m_dirty.clear();
            m_themeDirty = false;
            const QString applied = tr("Applied (revision %1)").arg(m_rev);
            const BarConfig &bar = m_controller->config().bar;
            // Drags save placement to disk directly, so a dock/float Apply
            // without Save must not leave a stale floating flag behind. Only
            // write when this apply actually moved or docked the bar; every
            // successful Apply otherwise created a config backup for nothing.
            const bool placementChanged = bar.floating != beforePlacement.floating ||
                                          bar.x != beforePlacement.x ||
                                          bar.y != beforePlacement.y;
            if (!placementChanged) {
                setStatus(applied);
                return;
            }
            const SaveResult savedPlacement = saveBarPlacement(bar.floating, bar.x, bar.y);
            if (savedPlacement.ok) {
                // Adopt the placement-only write as the new baseline, not just
                // its stamp: a later Save merges from this exact disk text.
                QFile file(qs(configFilePath()));
                if (file.open(QIODevice::ReadOnly)) {
                    m_originalText = QString::fromUtf8(file.readAll());
                    m_loadedStamp = fileStamp();
                }
                setStatus(applied);
            } else {
                setStatus(tr("Applied (revision %1), but bar position was not saved: %2")
                              .arg(m_rev)
                              .arg(qs(savedPlacement.error)));
            }
            return;
        }

        const QString error = qs(result.error);
        const bool stale = error.startsWith(QLatin1String("stale revision"));
        if (!stale || attempt == 1) {
            setStatus(tr("Apply failed: %1")
                          .arg(error.isEmpty() ? tr("unknown error") : error));
            return;
        }
        handleState();
    }
}

void PrefsWindow::save() {
    const QString path = qs(configFilePath());
    const QString stamp = fileStamp();
    if (!m_loadedStamp.isEmpty() && stamp != m_loadedStamp) {
        QString disk;
        {
            QFile file(path);
            if (file.open(QIODevice::ReadOnly))
                disk = QString::fromUtf8(file.readAll());
        }
        if (!disk.isEmpty() && placementOnlyChange(m_originalText, disk)) {
            // The bar moved itself while this window was open. Its placement
            // write is authoritative and our document was already rebased, so
            // keep working from the file on disk rather than warning.
            m_originalText = disk;
            m_loadedStamp = stamp;
        } else {
            QMessageBox box(this);
            box.setWindowTitle(tr("Config changed on disk"));
            box.setText(tr("config.toml was modified since this window loaded it."));
            box.setInformativeText(tr("Reload it and lose the edits here, or overwrite it?"));
            QPushButton *reload = box.addButton(tr("Reload"), QMessageBox::AcceptRole);
            QPushButton *overwrite =
                box.addButton(tr("Overwrite"), QMessageBox::DestructiveRole);
            box.addButton(QMessageBox::Cancel);
            box.exec();
            if (box.clickedButton() == reload) {
                load();
                emit reloadRequested();
                return;
            }
            if (box.clickedButton() != overwrite)
                return;
        }
    }

    const bool autoTheme = m_doc.getBool("theme_switch.auto", false);
    const PrefsSaveResult result =
        ::xerotop::saveConfigFile(m_originalText.toStdString(), saveConfigText().toStdString());
    if (!result.ok) {
        setStatus(tr("Save failed: %1").arg(qs(result.error)));
        return;
    }

    // The merge kept the old comments but may have changed formatting; adopt
    // what is actually on disk as the baseline for the next save.
    QFile file(path);
    if (file.open(QIODevice::ReadOnly))
        m_originalText = QString::fromUtf8(file.readAll());
    m_loadedStamp = fileStamp();
    m_dirty.clear();
    if (autoTheme)
        m_themeKeyPresent = m_themeKeyPresent || m_themeChosen;
    else
        m_configuredTheme = m_doc.getString("theme", QStringLiteral("default"));
    m_themeChosen = false;
    setStatus(tr("Saved to %1").arg(qs(result.path)));
}

void PrefsWindow::setStatus(const QString &text) {
    if (m_status)
        m_status->setText(text);
}

} // namespace xerotop
