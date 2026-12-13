#include "bar_window.h"

#include <algorithm>
#include <iostream>

#include <LayerShellQt/window.h>

#include <QApplication>
#include <QBoxLayout>
#include <QContextMenuEvent>
#include <QGuiApplication>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

#include "panels/panel.h"
#include "panels/panel_util.h"
#include "platform/power.h"
#include "platform/taskbar.h"
#include "platform/tray.h"
#include "style.h"
#include "widgets/meter_widgets.h"

namespace xerotop {
namespace {

bool isHorizontal(Edge edge) { return edge == Edge::Top || edge == Edge::Bottom; }

/// Clockwise rounded path with independent corner radii.
QPainterPath roundedPath(const QRectF &rect, BarCorners corners) {
    const qreal maxRadius = std::min(rect.width(), rect.height()) / 2.0;
    const qreal tl = std::clamp<qreal>(corners.topLeft, 0, maxRadius);
    const qreal tr = std::clamp<qreal>(corners.topRight, 0, maxRadius);
    const qreal bl = std::clamp<qreal>(corners.bottomLeft, 0, maxRadius);
    const qreal br = std::clamp<qreal>(corners.bottomRight, 0, maxRadius);

    const qreal left = rect.left();
    const qreal top = rect.top();
    const qreal right = rect.right();
    const qreal bottom = rect.bottom();

    QPainterPath path;
    path.moveTo(left + tl, top);
    path.lineTo(right - tr, top);
    if (tr > 0)
        path.arcTo(QRectF(right - 2 * tr, top, 2 * tr, 2 * tr), 90, -90);
    path.lineTo(right, bottom - br);
    if (br > 0)
        path.arcTo(QRectF(right - 2 * br, bottom - 2 * br, 2 * br, 2 * br), 0, -90);
    path.lineTo(left + bl, bottom);
    if (bl > 0)
        path.arcTo(QRectF(left, bottom - 2 * bl, 2 * bl, 2 * bl), 270, -90);
    path.lineTo(left, top + tl);
    if (tl > 0)
        path.arcTo(QRectF(left, top, 2 * tl, 2 * tl), 180, -90);
    path.closeSubpath();
    return path;
}

LayerShellQt::Window::Layer shellLayer(Layer layer) {
    switch (layer) {
    case Layer::Background: return LayerShellQt::Window::LayerBackground;
    case Layer::Bottom: return LayerShellQt::Window::LayerBottom;
    case Layer::Top: return LayerShellQt::Window::LayerTop;
    case Layer::Overlay: return LayerShellQt::Window::LayerOverlay;
    }
    return LayerShellQt::Window::LayerTop;
}

} // namespace

BarWindow::BarWindow(BarController *controller, QWidget *parent)
    : QWidget(parent), m_controller(controller), m_scheduler(this) {
    setObjectName(QStringLiteral("barRoot"));
    setWindowFlags(Qt::Window | Qt::FramelessWindowHint);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_NoSystemBackground);

    m_layout = new QBoxLayout(QBoxLayout::TopToBottom, this);
    m_layout->setContentsMargins(6, 6, 6, 6);
    m_layout->setSpacing(2);

    connect(m_controller, &BarController::stateChanged, this, &BarWindow::onControllerChanged);
    connect(&m_scheduler, &PanelScheduler::ticked, this, &BarWindow::onTick);

    // Create the native window now so layer-shell can attach before the first
    // show: scope is consumed when the shell surface is created.
    winId();
    if (QWindow *handle = windowHandle()) {
        connect(handle, &QWindow::screenChanged, this, &BarWindow::relayout);
    }
    connect(qGuiApp, &QGuiApplication::screenAdded, this, &BarWindow::relayout);
    connect(qGuiApp, &QGuiApplication::screenRemoved, this, &BarWindow::relayout);

    apply();
}

BarWindow::~BarWindow() { m_scheduler.stop(); }

void BarWindow::showBar() {
    winId();
    configureShell();
    show();
}

void BarWindow::clearPanels() {
    m_scheduler.stop();
    m_panels.clear();
    while (QLayoutItem *item = m_layout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
}

/// GTK allocates each panel its natural size and lets the bar overflow when the
/// content is taller than the surface. Qt's QBoxLayout instead squeezes the
/// widgets below their size hints when space runs out, which clips glyphs
/// *inside* a panel (e.g. the TOP rows). Tighten the gap between panels first,
/// down to zero, so their contents keep their natural height. This still fits
/// the whole panel set when it is only slightly taller than the bar.
void BarWindow::updatePanelSpacing() {
    constexpr int preferredSpacing = 2;
    const QMargins margins = m_layout->contentsMargins();
    const bool horizontal = m_layout->direction() == QBoxLayout::LeftToRight;
    const int available = horizontal ? width() - margins.left() - margins.right()
                                     : height() - margins.top() - margins.bottom();

    int needed = 0;
    for (Panel &panel : m_panels) {
        panel.widget->ensurePolished();
        const QSize hint = panel.widget->sizeHint();
        needed += horizontal ? hint.width() : hint.height();
    }

    int spacing = preferredSpacing;
    const int gaps = std::max(0, static_cast<int>(m_panels.size()) - 1);
    while (spacing > 0 && needed + spacing * gaps > available)
        --spacing;
    m_layout->setSpacing(spacing);
}

void BarWindow::refreshPanelLayouts() {
    for (Panel &panel : m_panels) {
        if (panel.relayout)
            panel.relayout();
    }
}

void BarWindow::applyThemeStyles() {
    const Theme &theme = m_controller->theme();
    const Config &config = m_controller->config();

    const int meterHeight = config.bar.meterThickness > 0
                                ? std::max(2, config.bar.meterThickness)
                                : std::max(2, theme.metrics.meterHeight > 0
                                                   ? theme.metrics.meterHeight
                                                   : 7);
    for (Graph *graph : findChildren<Graph *>()) {
        graph->setThemeAssets(&m_assets);
        graph->setThemeStyle(theme);
    }
    for (BarMeter *meter : findChildren<BarMeter *>()) {
        meter->setThemeAssets(&m_assets);
        meter->setThemeStyle(theme);
        meter->setMeterHeight(meterHeight);
    }
    for (CoresMeter *meter : findChildren<CoresMeter *>())
        meter->setThemeStyle(theme);
    for (PanelFrame *panel : findChildren<PanelFrame *>())
        panel->setTheme(theme, &m_assets);

    const int padding = std::max(0, theme.metrics.panelPadding);
    const int spacing = std::max(0, theme.metrics.panelSpacing);
    for (QWidget *panel : findChildren<QWidget *>()) {
        if (panel->property("role").toString() != QLatin1String("panel"))
            continue;
        if (auto *layout = qobject_cast<QVBoxLayout *>(panel->layout())) {
            layout->setContentsMargins(padding, 0, padding, 0);
            layout->setSpacing(spacing);
        }
    }
}

void BarWindow::apply() {
    m_scheduler.stop();
    clearPanels();
    restyle();
    relayout();
    rebuildPanels();
}

void BarWindow::restyle() {
    const Config &config = m_controller->config();
    const Theme &theme = m_controller->theme();
    setFont(barFont(theme, config));
    setStyleSheet(buildStylesheet(theme, config));
    m_assets.setTheme(theme);
    // Theme metrics and meter/chart styles apply to the existing widgets, so a
    // metrics-only edit never rebuilds the panels (and never drops graph
    // history).
    applyThemeStyles();
    // A font-size/theme edit changes both the panel size hints and the row
    // metrics (icons, value widths); let width-aware rows re-measure before
    // the panel spacing is recomputed.
    refreshPanelLayouts();
    updatePanelSpacing();
    // The root fill is painted by paintEvent; a color/opacity/corner change is
    // not necessarily visible to the style engine, so request a repaint.
    update();
}

void BarWindow::relayout() {
    const BarConfig &bar = m_controller->config().bar;
    m_layout->setDirection(isHorizontal(bar.edge) ? QBoxLayout::LeftToRight
                                                  : QBoxLayout::TopToBottom);
    // A length/thickness edit changes how much room the panels have. The
    // per-tick relayout is a no-op when the shell geometry is unchanged.
    if (configureShell()) {
        refreshPanelLayouts();
        updatePanelSpacing();
    }
}

QScreen *BarWindow::targetScreen() const {
    const std::string &monitor = m_controller->config().bar.monitor;
    const QList<QScreen *> screens = QGuiApplication::screens();
    if (monitor != "auto") {
        const QString wanted = QString::fromStdString(monitor);
        for (QScreen *screen : screens) {
            if (screen->name() == wanted)
                return screen;
        }
    }
    if (QWindow *handle = windowHandle()) {
        if (QScreen *screen = handle->screen())
            return screen;
    }
    return screens.isEmpty() ? nullptr : screens.front();
}

QPoint BarWindow::clampFloatingPosition(const QPoint &pos, const QSize &size) const {
    QScreen *screen = targetScreen();
    if (!screen)
        return pos;
    const QSize available = screen->geometry().size();
    const int maxX = std::max(0, available.width() - size.width());
    const int maxY = std::max(0, available.height() - size.height());
    return QPoint(std::clamp(pos.x(), 0, maxX), std::clamp(pos.y(), 0, maxY));
}

bool BarWindow::interactiveAt(const QPoint &pos) const {
    for (QWidget *widget = childAt(pos); widget && widget != this;
         widget = widget->parentWidget()) {
        if (widget->property("interactive").toBool())
            return true;
    }
    return false;
}

void BarWindow::savePlacement() {
    const BarConfig &bar = m_controller->config().bar;
    const SaveResult result = saveBarPlacement(bar.floating, bar.x, bar.y);
    if (!result.ok)
        std::cerr << "xerotop-qt: could not save bar position: " << result.error << '\n';
}

bool BarWindow::configureShell() {
    QWindow *handle = windowHandle();
    if (!handle) {
        winId();
        handle = windowHandle();
    }
    if (!handle)
        return false;

    auto *shell = LayerShellQt::Window::get(handle);
    if (!shell) {
        std::cerr << "xerotop-qt: layer-shell is unavailable; falling back to a normal window\n";
        return false;
    }

    // Frame callbacks, not widget paints, pace a drag: Qt may repaint many
    // times between two compositor frames, and only the latter tells us the
    // surface has actually moved to the last requested position.
    if (m_dragFrameWindow != handle) {
        if (m_dragFrameWindow)
            m_dragFrameWindow->removeEventFilter(this);
        handle->installEventFilter(this);
        m_dragFrameWindow = handle;
    }

    const BarConfig &bar = m_controller->config().bar;
    const bool horizontal = isHorizontal(bar.edge);
    QScreen *screen = targetScreen();

    const int thickness = std::max(1, bar.thickness);
    QSize desired;
    if (bar.floating) {
        // A free bar is exactly as long as its contents, so its surface size
        // follows the panel layout instead of a monitor edge. Freeze that size
        // during a drag: a live label changing width would otherwise resize the
        // surface (and shift the grab point) in the middle of the gesture.
        if (m_dragging && !m_dragSize.isEmpty()) {
            desired = m_dragSize;
        } else {
            const QSize hint = m_layout->sizeHint();
            desired = horizontal ? QSize(std::max(1, hint.width()), thickness)
                                 : QSize(thickness, std::max(1, hint.height()));
        }
        if (screen) {
            const QSize available = screen->geometry().size();
            desired.setWidth(std::min(desired.width(), available.width()));
            desired.setHeight(std::min(desired.height(), available.height()));
        }
    } else {
        int length = std::max(1, bar.length.px);
        if (bar.length.full) {
            length =
                screen ? (horizontal ? screen->geometry().width() : screen->geometry().height())
                       : thickness;
            length = std::max(1, length);
        }
        desired = horizontal ? QSize(length, thickness) : QSize(thickness, length);
    }

    LayerShellQt::Window::Anchors anchors;
    if (bar.floating) {
        // Pin the free bar's top-left corner. With only one anchor per axis the
        // compositor honours the desired size, and the margins become absolute
        // monitor coordinates, so a drag maps 1:1 to the surface.
        anchors |= LayerShellQt::Window::AnchorTop;
        anchors |= LayerShellQt::Window::AnchorLeft;
    } else {
        LayerShellQt::Window::Anchor main = LayerShellQt::Window::AnchorNone;
        LayerShellQt::Window::Anchor start = LayerShellQt::Window::AnchorNone;
        LayerShellQt::Window::Anchor end = LayerShellQt::Window::AnchorNone;
        switch (bar.edge) {
        case Edge::Right:
            main = LayerShellQt::Window::AnchorRight;
            start = LayerShellQt::Window::AnchorTop;
            end = LayerShellQt::Window::AnchorBottom;
            break;
        case Edge::Left:
            main = LayerShellQt::Window::AnchorLeft;
            start = LayerShellQt::Window::AnchorTop;
            end = LayerShellQt::Window::AnchorBottom;
            break;
        case Edge::Top:
            main = LayerShellQt::Window::AnchorTop;
            start = LayerShellQt::Window::AnchorLeft;
            end = LayerShellQt::Window::AnchorRight;
            break;
        case Edge::Bottom:
            main = LayerShellQt::Window::AnchorBottom;
            start = LayerShellQt::Window::AnchorLeft;
            end = LayerShellQt::Window::AnchorRight;
            break;
        }
        anchors |= main;
        if (bar.length.full) {
            anchors |= start;
            anchors |= end;
        } else {
            switch (bar.align) {
            case Align::Start: anchors |= start; break;
            case Align::End: anchors |= end; break;
            case Align::Center: break;
            }
        }
    }

    const LayerShellQt::Window::Layer layer = shellLayer(bar.layer);
    const bool exclusive =
        !bar.floating && (bar.layer == Layer::Top || bar.layer == Layer::Overlay);
    const int zone = exclusive ? thickness : 0;

    QMargins margins;
    if (bar.floating) {
        // `bar.x`/`bar.y` are monitor-relative, so they map straight onto the
        // top-left layer-shell margins.
        const QPoint pos = clampFloatingPosition(
            m_dragging ? m_dragPosition : QPoint(bar.x, bar.y), desired);
        margins = QMargins(pos.x(), pos.y(), 0, 0);
    }

    const bool unchanged = m_shellValid &&
                           static_cast<int>(anchors.toInt()) == m_shellAnchors &&
                           static_cast<int>(layer) == m_shellLayer && zone == m_shellZone &&
                           desired == m_shellSize && margins == m_shellMargins &&
                           screen == m_shellScreen;
    if (!unchanged) {
        shell->setScope(QStringLiteral("xerotop-qt"));
        shell->setCloseOnDismissed(false);
        shell->setActivateOnShow(false);
        shell->setKeyboardInteractivity(
            LayerShellQt::Window::KeyboardInteractivityNone);
        shell->setLayer(layer);
        shell->setAnchors(anchors);
        shell->setExclusiveZone(zone);
        shell->setWantsToBeOnActiveScreen(false);
        if (screen)
            shell->setScreen(screen);
        shell->setMargins(margins);
        shell->setDesiredSize(desired);

        m_shellValid = true;
        m_shellAnchors = anchors.toInt();
        m_shellLayer = static_cast<int>(layer);
        m_shellZone = zone;
        m_shellSize = desired;
        m_shellMargins = margins;
        m_shellScreen = screen;
        if (m_dragging)
            m_dragCommitted = m_dragPosition;

        // Layer-shell state is double buffered and only takes effect on a
        // surface commit. A placement-only change leaves the contents looking
        // identical, so Qt would not otherwise schedule a frame; without this
        // the bar moves in jumps (or only on release) instead of following the
        // drag. Mark the widget dirty so the next frame commits the margins.
        update();
    }

    setFixedSize(desired);
    if (m_dragging)
        setCursor(Qt::ClosedHandCursor);
    else if (bar.floating)
        setCursor(Qt::OpenHandCursor);
    else
        unsetCursor();
    return !unchanged;
}

void BarWindow::rebuildPanels() {
    const Config &config = m_controller->config();
    const Theme &theme = m_controller->theme();
    const bool horizontal = isHorizontal(config.bar.edge);
    const bool smooth = onBattery() ? config.bar.smoothBattery : config.bar.smooth;

    bool wantsTaskbar = false;
    bool wantsTray = false;
    for (const PanelConfig &panel : config.panel) {
        if (panel.kind == "tasks")
            wantsTaskbar = true;
        else if (panel.kind == "tray")
            wantsTray = true;
    }
    if (wantsTaskbar && !m_taskbarHost)
        m_taskbarHost = std::make_unique<TaskbarHost>();
    if (wantsTray && !m_trayHost)
        m_trayHost = std::make_unique<TrayHost>();

    PanelContext context{config, theme, horizontal, smooth, {}};
    context.currentConfig = [this]() -> const Config & { return m_controller->config(); };
    context.taskbar = m_taskbarHost.get();
    context.tray = m_trayHost.get();
    context.assets = &m_assets;

    const auto build = [&](const PanelConfig &panelConfig) {
        if (auto panel = buildPanel(panelConfig, context)) {
            m_layout->addWidget(panel->widget);
            m_panels.push_back(std::move(*panel));
        }
    };
    if (config.bar.reverse) {
        for (auto it = config.panel.rbegin(); it != config.panel.rend(); ++it)
            build(*it);
    } else {
        for (const PanelConfig &panelConfig : config.panel)
            build(panelConfig);
    }

    // GTK packs panels at the start of the box; the remainder of a full-length
    // bar stays empty instead of stretching the panels to fill it.
    m_layout->addStretch(1);

    // Prime once so the bar is not blank before the first tick.
    for (Panel &panel : m_panels) {
        if (panel.update)
            panel.update();
    }

    updatePanelSpacing();
    // A free bar is sized to its contents, so the shell geometry has to be
    // recomputed once the panels exist.
    relayout();

    // Panels only receive their real width once the bar layout has run. Queue
    // one re-measure so narrow rows settle before the first paint (the resize
    // events usually do this already, but a panel whose hint fits exactly may
    // never be resized).
    QTimer::singleShot(0, this, [this] {
        refreshPanelLayouts();
        updatePanelSpacing();
        relayout();
    });

    m_scheduler.start(&m_panels, config.power.batteryIntervalMultiplier, config.bar.smooth,
                      config.bar.smoothBattery);
}

void BarWindow::onTick() {
    // Cheap: configureShell caches identical requests, and this keeps the bar
    // pinned when outputs are added, removed or resized.
    relayout();
}

void BarWindow::onControllerChanged() {
    const Needs needs = m_controller->pendingNeeds();
    if (needs.full) {
        apply();
        return;
    }
    if (needs.restyle)
        restyle();
    if (needs.relayout)
        relayout();
    // `mail` and `header` edits are read live by their panels (the header
    // command is resolved at click time), so they need no rebuild here.
    if (needs.mail) {
        for (Panel &panel : m_panels) {
            if (panel.mailConfigChanged)
                panel.mailConfigChanged();
        }
    }
    if (needs.smooth) {
        const BarConfig &bar = m_controller->config().bar;
        const bool smooth = onBattery() ? bar.smoothBattery : bar.smooth;
        for (Panel &panel : m_panels) {
            if (panel.setSmooth)
                panel.setSmooth(smooth);
        }
    }
    // themeSync is driven by the app-level theme switcher (Phase 5).
}

void BarWindow::requestPreferences() { emit preferencesRequested(); }

void BarWindow::dragPositionApplied() {
    if (!m_dragging)
        return;
    // This frame presented the surface at the last requested position, so that
    // is where the compositor computes pointer coordinates from now on.
    m_dragApplied = m_dragCommitted;
    if (!m_dragDirty)
        return;
    m_dragDirty = false;
    // Collapse every pointer sample since the previous frame into a single
    // target. Deriving the target per event makes each one add a step against a
    // surface that lags behind, and feeding those requests back as "applied"
    // compounds the error into a fast left/right bounce at the screen edges.
    const QSize size = m_dragSize.isEmpty() ? this->size() : m_dragSize;
    const QPoint target =
        clampFloatingPosition(m_dragApplied + m_dragLocal - m_dragGrab, size);
    if (target != m_dragPosition) {
        m_dragPosition = target;
        configureShell();
    }
}

void BarWindow::mousePressEvent(QMouseEvent *event) {
    const BarConfig &bar = m_controller->config().bar;
    if (event->button() == Qt::LeftButton && bar.floating && !interactiveAt(event->pos())) {
        m_dragging = true;
        // Layer-shell reports pointer positions relative to the surface it has
        // actually placed, not the position a pending request asks for. Track
        // the applied position and derive one target per frame from it, so
        // motion that outruns the compositor cannot accumulate into an
        // overshoot (which would clamp at one screen edge and bounce back).
        m_dragGrab = event->position().toPoint();
        m_dragLocal = m_dragGrab;
        m_dragDirty = false;
        m_dragSize = m_shellValid && !m_shellSize.isEmpty() ? m_shellSize : size();
        m_dragWindowStart =
            clampFloatingPosition(QPoint(bar.x, bar.y), m_dragSize);
        m_dragPosition = m_dragWindowStart;
        m_dragApplied = m_dragWindowStart;
        m_dragCommitted = m_dragWindowStart;
        setCursor(Qt::ClosedHandCursor);
        event->accept();
        return;
    }
    QWidget::mousePressEvent(event);
}

void BarWindow::mouseMoveEvent(QMouseEvent *event) {
    if (!m_dragging) {
        QWidget::mouseMoveEvent(event);
        return;
    }
    // Only remember the newest sample. The surface may still be at an older
    // position, so combining this coordinate with a stale applied position per
    // event is what made fast motion overshoot; a frame callback in
    // eventFilter() turns the latest sample into one target.
    m_dragLocal = event->position().toPoint();
    m_dragDirty = true;
    // QWindow::requestUpdate is delivered on a compositor frame callback, so
    // the target is only recomputed once the previous margins have landed.
    if (QWindow *handle = windowHandle())
        handle->requestUpdate();
    event->accept();
}

void BarWindow::mouseReleaseEvent(QMouseEvent *event) {
    if (!m_dragging || event->button() != Qt::LeftButton) {
        QWidget::mouseReleaseEvent(event);
        return;
    }

    // `m_dragPosition` already is the cursor's position from the last frame.
    // Do not recompute it from the release event: Wayland button events carry
    // no coordinates, so Qt repeats the last motion's surface-local position,
    // which is stale once the bar has moved under the cursor. Only a motion
    // that arrived after the last frame still needs folding in.
    if (m_dragDirty) {
        m_dragDirty = false;
        const QSize size = m_dragSize.isEmpty() ? this->size() : m_dragSize;
        m_dragPosition =
            clampFloatingPosition(m_dragCommitted + m_dragLocal - m_dragGrab, size);
    }
    m_dragging = false;
    if (m_dragPosition == m_dragWindowStart) {
        configureShell(); // restore the open-hand cursor
        event->accept();
        return;
    }

    Config next = m_controller->config();
    next.bar.x = m_dragPosition.x();
    next.bar.y = m_dragPosition.y();
    const ApplyResult result = m_controller->apply(next, m_controller->theme());
    if (!result.ok) {
        std::cerr << "xerotop-qt: could not move the bar: " << result.error << '\n';
    } else {
        savePlacement();
    }
    event->accept();
}

bool BarWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_dragFrameWindow && event->type() == QEvent::UpdateRequest)
        dragPositionApplied();
    return QWidget::eventFilter(watched, event);
}

void BarWindow::paintEvent(QPaintEvent *) {
    const BarConfig &bar = m_controller->config().bar;
    const Theme &theme = m_controller->theme();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPainterPath path = roundedPath(QRectF(rect()), barCorners(bar));

    if (theme.surfaces.bar) {
        painter.save();
        painter.setClipPath(path);
        if (!m_assets.paint(painter, QRectF(rect()), *theme.surfaces.bar))
            painter.fillPath(path, barBackground(theme, m_controller->config()));
        painter.restore();
        return;
    }
    painter.fillPath(path, barBackground(theme, m_controller->config()));
}

void BarWindow::contextMenuEvent(QContextMenuEvent *event) {
    // Only dead space: interactive panels own their right-clicks.
    if (interactiveAt(event->pos())) {
        event->ignore();
        return;
    }

    const BarConfig &bar = m_controller->config().bar;
    QMenu menu(this);
    menu.setProperty("role", "ctx-menu");
    QAction *preferences = menu.addAction(tr("Preferences"));
    QAction *floating = menu.addAction(tr("Move bar freely"));
    floating->setCheckable(true);
    floating->setChecked(bar.floating);
    menu.addSeparator();
    QAction *quit = menu.addAction(tr("Quit xerotop-qt"));
    QAction *chosen = menu.exec(event->globalPos());
    if (chosen == preferences) {
        requestPreferences();
    } else if (chosen == floating) {
        Config next = m_controller->config();
        next.bar.floating = floating->isChecked();
        if (next.bar.floating) {
            // Start the free bar where the user opened the menu, clamped to
            // the monitor by configureShell().
            QPoint cursor = event->globalPos();
            if (QScreen *screen = targetScreen())
                cursor -= screen->geometry().topLeft();
            next.bar.x = cursor.x();
            next.bar.y = cursor.y();
        }
        const ApplyResult result = m_controller->apply(next, m_controller->theme());
        if (!result.ok)
            std::cerr << "xerotop-qt: could not toggle free mode: " << result.error << '\n';
        else
            savePlacement();
    } else if (chosen == quit) {
        emit quitRequested();
    }
    event->accept();
}

} // namespace xerotop
