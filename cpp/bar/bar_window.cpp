#include "bar_window.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>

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

#include <qguiapplication.h>
#include <qguiapplication_platform.h>

#include "chart_scale.h"
#include "config.h"
#include "drag_trace.h"
#include "floating_drag.h"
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

void applyTextShadows(QWidget *root, const Theme &theme) {
    for (QLabel *candidate : root->findChildren<QLabel *>()) {
        auto *label = dynamic_cast<ShadowLabel *>(candidate);
        if (!label)
            continue;
        const QString role = label->property("role").toString();
        const char *key = role == QLatin1String("clock-time") ? "clock"
                          : role == QLatin1String("value") ? "value"
                          : role == QLatin1String("label") ? "label" : nullptr;
        if (!key) {
            label->setTextShadow(std::nullopt);
            continue;
        }
        const auto it = theme.textShadows.find(key);
        label->setTextShadow(it == theme.textShadows.end()
                                 ? std::optional<ThemeTextShadow>{}
                                 : std::optional<ThemeTextShadow>{it->second});
    }
}

/// Frame strip extents as authored: krellix frames a vertical stack. A
/// horizontal bar transposes that layout (x <-> y), so `top` leads on the left,
/// `bottom` trails on the right and the side rails run along the top and bottom.
struct FrameInsets {
    int top = 0;
    int bottom = 0;
    int left = 0;
    int right = 0;
};

/// `cross` is the bar's thickness, across which the stack is framed.
FrameInsets frameInsets(const ThemeSurfaces &surfaces, const ThemeAssets &assets, int cross) {
    const auto extent = [&assets](const std::optional<ThemeSurface> &surface, bool horizontal) {
        if (!surface)
            return 0;
        if (surface->thickness > 0)
            return surface->thickness;
        const QSize size = assets.imageSize(*surface);
        return horizontal ? size.height() : size.width();
    };
    FrameInsets insets;
    insets.top = std::max(0, extent(surfaces.frameTop, true));
    insets.bottom = std::max(0, extent(surfaces.frameBottom, true));
    insets.left = std::max(0, extent(surfaces.frameLeft, false));
    insets.right = std::max(0, extent(surfaces.frameRight, false));
    // A stretched footer spans the space between the rails and keeps its aspect.
    if (surfaces.frameBottom && surfaces.frameBottom->mode == SurfaceMode::Stretch &&
        surfaces.frameBottom->thickness == 0) {
        const QSize footer = assets.imageSize(*surfaces.frameBottom);
        if (footer.width() > 0) {
            const int inner = std::max(0, cross - insets.left - insets.right);
            insets.bottom = static_cast<int>(
                std::lround(inner * static_cast<double>(footer.height()) / footer.width()));
        }
    }
    return insets;
}

int topBannerHeight(const std::optional<ThemeTopBanner> &banner, const ThemeAssets &assets,
                    int innerWidth, int availableHeight) {
    if (!banner)
        return 0;
    const QSize image = assets.imageSize(banner->surface);
    if (image.isEmpty())
        return 0;
    int height = banner->height > 0 ? banner->height : image.height();
    if (banner->keepAspect && image.width() > 0)
        height = static_cast<int>(std::lround(
            std::max(0, innerWidth) * static_cast<double>(image.height()) / image.width()));
    height = std::max(0, height);
    // Leave at least two pixels for the panel stack; never clip its contents
    // just to force the banner into a user-fixed bar size.
    return height + 2 <= std::max(0, availableHeight) ? height : 0;
}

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
    for (QScreen *screen : QGuiApplication::screens())
        watchScreen(screen);
    connect(qGuiApp, &QGuiApplication::screenAdded, this, [this](QScreen *screen) {
        watchScreen(screen);
        onScreenTopologyChanged();
    });
    connect(qGuiApp, &QGuiApplication::screenRemoved, this,
            [this](QScreen *) { onScreenTopologyChanged(); });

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

int BarWindow::bannerHeight() const {
    const BarConfig &bar = m_controller->config().bar;
    const ThemeSurfaces &surfaces = m_controller->theme().surfaces;
    const FrameInsets frame = frameInsets(surfaces, m_assets, bar.thickness);
    if (isHorizontal(bar.edge)) {
        // The thickness limits its height; the side rails run above and below.
        return topBannerHeight(surfaces.top, m_assets, width() - 12 - frame.top - frame.bottom,
                               bar.thickness - 12 - frame.left - frame.right);
    }
    // A vertical bar limits it by length. A floating bar grows to fit.
    const int available =
        bar.floating ? QWIDGETSIZE_MAX : height() - 12 - frame.top - frame.bottom;
    return topBannerHeight(surfaces.top, m_assets, bar.thickness - 12 - frame.left - frame.right,
                           available);
}

void BarWindow::updateFrameMargins() {
    const BarConfig &bar = m_controller->config().bar;
    const FrameInsets frame =
        frameInsets(m_controller->theme().surfaces, m_assets, bar.thickness);
    const int banner = bannerHeight();
    if (isHorizontal(bar.edge)) {
        m_layout->setContentsMargins(6 + frame.top, 6 + frame.left + banner, 6 + frame.bottom,
                                     6 + frame.right);
    } else {
        m_layout->setContentsMargins(6 + frame.left, 6 + frame.top + banner, 6 + frame.right,
                                     6 + frame.bottom);
    }
}

void BarWindow::resizeEvent(QResizeEvent *event) {
    QWidget::resizeEvent(event);
    // A layer surface gets its final length from the compositor, later than
    // the first restyle, and the banner fit depends on it.
    updateFrameMargins();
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
    m_assets.setOpacityMultiplier(config.bar.opacity);
    const Palette palette = theme.palette();
    const auto colorForRole = [&palette](const QString &role) -> std::optional<Rgba> {
        if (role == QLatin1String("green"))
            return palette.green;
        if (role == QLatin1String("cyan"))
            return palette.cyan;
        if (role == QLatin1String("amber"))
            return palette.amber;
        if (role == QLatin1String("red"))
            return palette.red;
        if (role == QLatin1String("violet"))
            return palette.violet;
        return std::nullopt;
    };

    const int meterHeight = config.bar.meterThickness > 0
                                ? std::max(2, config.bar.meterThickness)
                                : std::max(2, theme.metrics.meterHeight > 0
                                                   ? theme.metrics.meterHeight
                                                   : 7);
    for (Graph *graph : findChildren<Graph *>()) {
        const QString role = graph->property("colorRole").toString();
        if (role == QLatin1String("stack_cpu")) {
            graph->setSeriesColor(0, palette.amber);
            graph->setSeriesColor(1, palette.red);
            graph->setSeriesColor(2, palette.violet);
        } else if (const auto color = colorForRole(role)) {
            graph->setSeriesColor(0, *color);
        }
        graph->setThemeAssets(&m_assets);
        graph->setThemeStyle(theme);
    }
    for (BarMeter *meter : findChildren<BarMeter *>()) {
        meter->setThemeAssets(&m_assets);
        meter->setThemeStyle(theme);
        meter->setMeterHeight(meterHeight);
        // An active alert keeps its warning/alarm colour across theme edits;
        // otherwise the meter returns to its role or explicit base colour.
        applyMeterAlert(meter, alertState(meter), theme);
    }
    for (CoresMeter *meter : findChildren<CoresMeter *>()) {
        const QString role = meter->property("colorRole").toString();
        if (const auto color = colorForRole(role))
            meter->setColor(*color);
        meter->setThemeStyle(theme);
    }
    for (PanelFrame *panel : findChildren<PanelFrame *>())
        panel->setTheme(theme, &m_assets);
    for (PanelIconLabel *icon : findChildren<PanelIconLabel *>())
        icon->setTheme(theme, &m_assets, icon->property("panel-kind").toString().toStdString());
    for (NetLedIndicator *led : findChildren<NetLedIndicator *>())
        led->setTheme(theme, &m_assets);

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
    // Heading position is a layout property, but it is applied in place so a
    // theme edit never drops chart history.
    applyHeadingPlacement(this, theme);
}

void BarWindow::applyPanelOptions() {
    const Config &config = m_controller->config();
    // GKrellM themes read their charts with the reading on the chart. The
    // tri-state config wins so a user can always override the theme.
    const bool themeOverlay = m_controller->theme().chartTextOverlay.value_or(false);
    const OverlayTextCorner themeCorner =
        m_controller->theme().chartTextCorner.value_or(OverlayTextCorner::Auto);
    for (Panel &panel : m_panels) {
        if (panel.configIndex >= config.panel.size())
            continue;
        const PanelConfig &pc = config.panel[panel.configIndex];
        if (panel.setTextOverlayCorner)
            panel.setTextOverlayCorner(pc.overlayTextCorner.value_or(themeCorner));
        if (panel.setTextOverlay)
            panel.setTextOverlay(pc.overlayText.value_or(themeOverlay));
        if (panel.setNetLedMode)
            panel.setNetLedMode(pc.netLeds.value_or(NetLedMode::Auto));
        if (panel.setBarVisible)
            panel.setBarVisible(pc.showBar.value_or(false));
        if (panel.refreshConfig)
            panel.refreshConfig(pc);
        applyChartScale(panel, pc, config.bar);
    }
}

void BarWindow::applyChartScale(Panel &panel, const PanelConfig &pc, const BarConfig &bar) {
    // Opt-in GKrellM/krellix chart scaling. It is resolved per panel and
    // applied to the existing graphs in place, so toggling `graph_scale`,
    // `[bar] follow_theme_charts` or a theme's `[graph] scale_profile` never
    // drops graph history. `Legacy` restores the construction-time scaling,
    // and setChartScale() ignores a repeat of the current state.
    const ChartKind kind = chartKindFor(pc.kind);
    if (kind == ChartKind::None || !panel.widget)
        return;
    const ChartScale scale = resolveChartScale(pc, bar, m_controller->theme());
    for (Graph *graph : panel.widget->findChildren<Graph *>())
        graph->setChartScale(scale, kind);
}

void BarWindow::apply() {
    m_scheduler.stop();
    clearPanels();
    restyle();
    relayout();
    rebuildPanels();
    // rebuildPanels() primes from the config only; apply the theme's overlay
    // default now that the per-panel callbacks exist.
    applyPanelOptions();
}

void BarWindow::restyle() {
    const Config &config = m_controller->config();
    const Theme &theme = m_controller->theme();
    setFont(barFont(theme, config));
    setStyleSheet(buildStylesheet(theme, config));
    // Shadows are painted by lightweight labels, not graphics effects.
    applyTextShadows(this, theme);
    m_assets.setTheme(theme);
    updateFrameMargins();
    // Theme metrics and meter/chart styles apply to the existing widgets, so a
    // metrics-only edit never rebuilds the panels (and never drops graph
    // history).
    applyThemeStyles();
    applyPanelOptions();
    // A font-size/theme edit changes both the panel size hints and the row
    // metrics (icons, value widths); let width-aware rows re-measure before
    // the panel spacing is recomputed.
    refreshPanelLayouts();
    updatePanelSpacing();
    relayout();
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
    bool geometryChanged = configureShell();
    const QMargins beforeFrames = m_layout->contentsMargins();
    updateFrameMargins();
    if (m_layout->contentsMargins() != beforeFrames)
        geometryChanged = configureShell() || geometryChanged;
    if (geometryChanged) {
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

void BarWindow::watchScreen(QScreen *screen) {
    if (!screen || m_watchedScreens.contains(screen))
        return;
    m_watchedScreens.insert(screen);

    // A geometry-only change (DPMS wake, mode switch) does not alter the
    // desired size of a fixed-length bar, so the normal geometry comparison
    // would skip the commit. Mark the shell for a fresh surface instead.
    const auto changed = [this, screen] {
        if (screen == targetScreen()) {
            m_forceShellReattach = true;
            relayout();
        }
    };
    connect(screen, &QScreen::geometryChanged, this, changed);
    connect(screen, &QScreen::refreshRateChanged, this, changed);
    connect(screen, &QObject::destroyed, this, [this, screen] {
        m_watchedScreens.remove(screen);
    });
}

void BarWindow::onScreenTopologyChanged() {
    ++m_screenGeneration;
    m_forceShellReattach = true;
    relayout();
}

void BarWindow::reattachShell() {
    m_reattachPending = false;
    if (!isVisible())
        return;
    // Layer-shell-qt binds the output when it creates the shell surface and
    // does not react to later screenChanged signals. The compositor has already
    // closed the old surface when its output went away; a hide/show cycle maps
    // a new one on the current target screen without rebuilding any panels.
    hide();
    show();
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

void BarWindow::persistPlacement() {
    const BarConfig &bar = m_controller->config().bar;

    // Avoid rewriting config (and its backup) on every quit when the bar has
    // not moved since the last drag/toggle/Apply already saved it.
    std::error_code error;
    if (std::filesystem::exists(configPath(), error)) {
        std::ifstream input(configPath(), std::ios::binary);
        if (input) {
            std::ostringstream buffer;
            buffer << input.rdbuf();
            Diagnostics diagnostics;
            const Config onDisk = parseConfigText(buffer.str(), &diagnostics, true);
            if (diagnostics.ok() && onDisk.bar.floating == bar.floating &&
                onDisk.bar.x == bar.x && onDisk.bar.y == bar.y)
                return;
        }
    }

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

    // An output reset invalidates the compositor-side surface even when all
    // cached numbers still match. Force a recommit and a fresh layer surface.
    const bool reattach = m_forceShellReattach || screen != m_shellScreen ||
                          m_shellScreenGeneration != m_screenGeneration;
    const bool geometryUnchanged = static_cast<int>(anchors.toInt()) == m_shellAnchors &&
                                   static_cast<int>(layer) == m_shellLayer &&
                                   zone == m_shellZone && desired == m_shellSize;
    const bool unchanged = m_shellValid && !reattach && geometryUnchanged &&
                           margins == m_shellMargins;
    if (m_shellValid && !reattach && geometryUnchanged && margins != m_shellMargins) {
        // Dragging/free-positioning only changes margins. The other properties
        // are unchanged and layer-shell-qt ignores a setter whose value did not
        // change, so skipping them only avoids redundant calls. setMargins()
        // sends set_margin but does not commit: the new position takes effect
        // when Qt next paints and commits, which is why update() follows. That
        // repaint and commit, not the setters, is the cost of a drag frame.
        shell->setMargins(margins);
        m_shellMargins = margins;
        if (m_dragging) {
            m_dragCommitted = m_dragPosition;
            DragTrace::get().record("margin", 0, {}, m_dragCommitted, m_dragApplied, m_dragPosition,
                                    0);
        }
        update();
    } else if (!unchanged) {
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
        m_shellScreenGeneration = m_screenGeneration;
        m_forceShellReattach = false;
        if (m_dragging) {
            m_dragCommitted = m_dragPosition;
            DragTrace::get().record("margin", 0, {}, m_dragCommitted, m_dragApplied, m_dragPosition,
                                    0);
        }

        // The output is chosen at surface creation, so a topology/geometry
        // change must remap the window, not just resend layer-shell state.
        // Queue it outside this call: relayout() also runs from paint/resize
        // paths, where hiding the widget in place would be unsafe.
        if (reattach && isVisible() && !m_reattachPending) {
            m_reattachPending = true;
            QMetaObject::invokeMethod(this, [this] { reattachShell(); }, Qt::QueuedConnection);
        }

        // Layer-shell state is double buffered and only takes effect on a
        // surface commit. A placement-only change leaves the contents looking
        // identical, so Qt would not otherwise schedule a frame; without this
        // the bar moves in jumps (or only on release) instead of following the
        // drag. Mark the widget dirty so the next frame commits the margins.
        update();
    }

    if (size() != desired)
        setFixedSize(desired);
    const Qt::CursorShape wantedCursor = m_dragging ? Qt::ClosedHandCursor
                                          : bar.floating ? Qt::OpenHandCursor
                                                         : Qt::ArrowCursor;
    if (wantedCursor == Qt::ArrowCursor) {
        if (cursor().shape() != Qt::ArrowCursor)
            unsetCursor();
    } else if (cursor().shape() != wantedCursor) {
        setCursor(wantedCursor);
    }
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

    const auto build = [&](const PanelConfig &panelConfig, std::size_t index) {
        PanelContext panelContext = context;
        panelContext.panelKind = panelConfig.kind;
        if (auto panel = buildPanel(panelConfig, panelContext)) {
            panel->configIndex = index;
            m_layout->addWidget(panel->widget);
            m_panels.push_back(std::move(*panel));
        }
    };
    if (config.bar.reverse) {
        for (std::size_t i = config.panel.size(); i-- > 0;)
            build(config.panel[i], i);
    } else {
        for (std::size_t i = 0; i < config.panel.size(); ++i)
            build(config.panel[i], i);
    }
    applyTextShadows(this, theme);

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
    if (needs.barCadence) {
        const Config &config = m_controller->config();
        for (Panel &panel : m_panels) {
            if (panel.refreshBarCadence && panel.configIndex < config.panel.size())
                panel.refreshBarCadence(config.panel[panel.configIndex]);
        }
    }
    if (needs.panelIntervals) {
        const Config &config = m_controller->config();
        for (Panel &panel : m_panels) {
            if (!panel.refreshInterval || panel.configIndex >= config.panel.size())
                continue;
            if (const auto interval = panel.refreshInterval(config.panel[panel.configIndex]))
                panel.interval = *interval;
        }
    }
    // themeSync is driven by the app-level theme switcher (Phase 5).
}

void BarWindow::requestPreferences() { emit preferencesRequested(); }

void BarWindow::dragPositionApplied() {
    if (!m_dragging)
        return;
    // This frame presented the surface at the last requested position.
    m_dragApplied = m_dragCommitted;
    DragTrace &trace = DragTrace::get();
    if (trace.enabled()) {
        trace.record("frame", 0, m_dragLocal, m_dragCommitted, m_dragApplied, m_dragPosition,
                     trace.takeMoves());
    }

    const QSize size = m_dragSize.isEmpty() ? this->size() : m_dragSize;
    QPoint target = m_dragPosition;
    if (m_dragUseRelative) {
        if (m_relativePointer.active()) {
            const auto delta = m_relativePointer.take();
            if (delta.valid) {
                m_dragRelDx += delta.dx;
                m_dragRelDy += delta.dy;
                // Clamp the accumulator so reversing from an edge is immediate.
                const QPoint unclamped(static_cast<int>(std::lround(m_dragWindowStart.x() + m_dragRelDx)),
                                       static_cast<int>(std::lround(m_dragWindowStart.y() + m_dragRelDy)));
                const QPoint clamped = clampFloatingPosition(unclamped, size);
                if (unclamped.x() != clamped.x())
                    m_dragRelDx = clamped.x() - m_dragWindowStart.x();
                if (unclamped.y() != clamped.y())
                    m_dragRelDy = clamped.y() - m_dragWindowStart.y();
                target = clamped;
                m_dragDirty = false;
                if (DragTrace &trace = DragTrace::get(); trace.enabled()) {
                    trace.record("rel", 0,
                                 {static_cast<int>(std::lround(delta.dx * 1000.0)),
                                  static_cast<int>(std::lround(delta.dy * 1000.0))},
                                 m_dragCommitted, m_dragApplied,
                                 {static_cast<int>(std::lround(m_dragRelDx)),
                                  static_cast<int>(std::lround(m_dragRelDy))},
                                 0);
                }
            }
        }
        // If no relative delta arrived, keep the last target.
    } else {
        if (!m_dragDirty)
            return;
        m_dragDirty = false;
        // Collapse every pointer sample since the previous frame into a single
        // target derived from the actually-presented position.
        target = clampFloatingPosition(m_dragApplied + m_dragLocal - m_dragGrab, size);
    }

    if (target != m_dragPosition) {
        m_dragPosition = target;
        configureShell();
    }
}

void BarWindow::mousePressEvent(QMouseEvent *event) {
    const BarConfig &bar = m_controller->config().bar;
    if (event->button() == Qt::LeftButton && bar.floating && !interactiveAt(event->pos())) {
        m_dragging = true;
        m_dragGrab = event->position().toPoint();
        m_dragLocal = m_dragGrab;
        m_dragDirty = false;
        m_dragSize = m_shellValid && !m_shellSize.isEmpty() ? m_shellSize : size();
        m_dragWindowStart =
            clampFloatingPosition(QPoint(bar.x, bar.y), m_dragSize);
        m_dragPosition = m_dragWindowStart;
        m_dragApplied = m_dragWindowStart;
        m_dragCommitted = m_dragWindowStart;
        m_dragRelDx = 0.0;
        m_dragRelDy = 0.0;
        m_dragUseRelative = false;

        // Preferred: relative-pointer deltas are independent of surface position.
        if (auto *native = qGuiApp ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr) {
            RelativePointer::ensureManager(native->display());
            if (m_relativePointer.start(native->pointer()))
                m_dragUseRelative = true;
        }
        if (DragTrace::get().enabled()) {
            DragTrace::get().takeMoves();
            DragTrace::get().record("press", 0, m_dragGrab, m_dragCommitted, m_dragApplied,
                                    m_dragPosition, m_dragUseRelative ? 1 : 0);
        }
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
    // In relative mode the authoritative delta comes from wl_pointer relative
    // motion, drained on frame callback. Keep the local sample only for trace
    // / fallback and to preserve the existing drag feel.
    m_dragLocal = event->position().toPoint();
    m_dragDirty = true;
    if (DragTrace &trace = DragTrace::get(); trace.enabled()) {
        trace.record("move", static_cast<unsigned long>(event->timestamp()), m_dragLocal,
                     m_dragCommitted, m_dragApplied, m_dragPosition, trace.noteMove());
    }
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

    const QSize size = m_dragSize.isEmpty() ? this->size() : m_dragSize;
    if (m_dragUseRelative && m_relativePointer.active()) {
        const auto delta = m_relativePointer.take();
        if (delta.valid) {
            m_dragRelDx += delta.dx;
            m_dragRelDy += delta.dy;
            const QPoint unclamped(static_cast<int>(std::lround(m_dragWindowStart.x() + m_dragRelDx)),
                                   static_cast<int>(std::lround(m_dragWindowStart.y() + m_dragRelDy)));
            m_dragPosition = clampFloatingPosition(unclamped, size);
        }
        m_relativePointer.stop();
        m_dragUseRelative = false;
    } else if (m_dragDirty) {
        // `m_dragPosition` is usually already the last frame's target. Do not
        // recompute from the release event: Wayland button events carry no
        // coordinates, so Qt repeats a stale surface-local position. Only fold
        // in motion that arrived after the last frame.
        m_dragDirty = false;
        m_dragPosition =
            clampFloatingPosition(m_dragCommitted + m_dragLocal - m_dragGrab, size);
    }
    if (DragTrace &trace = DragTrace::get(); trace.enabled()) {
        trace.record("release", 0, m_dragLocal, m_dragCommitted, m_dragApplied, m_dragPosition,
                     0);
        trace.flush();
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
        persistPlacement();
    }
    event->accept();
}

bool BarWindow::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_dragFrameWindow && event->type() == QEvent::UpdateRequest)
        dragPositionApplied();
    return QWidget::eventFilter(watched, event);
}

void BarWindow::paintEvent(QPaintEvent *) {
    const DragTrace::PaintScope paintTrace(m_dragging);
    const BarConfig &bar = m_controller->config().bar;
    const Theme &theme = m_controller->theme();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QPainterPath path = roundedPath(QRectF(rect()), barCorners(bar));
    painter.save();
    painter.setClipPath(path);
    if (theme.surfaces.bar) {
        if (!m_assets.paint(painter, QRectF(rect()), *theme.surfaces.bar))
            painter.fillPath(path, barBackground(theme, m_controller->config()));
    } else {
        painter.fillPath(path, barBackground(theme, m_controller->config()));
    }

    const bool horizontal = isHorizontal(bar.edge);
    const int cross = horizontal ? height() : width();
    const int length = horizontal ? width() : height();
    const FrameInsets frame = frameInsets(theme.surfaces, m_assets, cross);
    const auto paintStrip = [this, &painter](const std::optional<ThemeSurface> &surface,
                                             const QRectF &target) {
        if (surface && !target.isEmpty())
            m_assets.paint(painter, target, *surface);
    };
    // Strips are placed as for a vertical bar, then transposed if horizontal.
    painter.save();
    if (horizontal)
        painter.setTransform(QTransform(0, 1, 1, 0, 0, 0), true);
    const bool stretched = theme.surfaces.frameBottom &&
                           theme.surfaces.frameBottom->mode == SurfaceMode::Stretch;
    paintStrip(theme.surfaces.frameTop, QRectF(0, 0, cross, frame.top));
    paintStrip(theme.surfaces.frameBottom,
               stretched ? QRectF(frame.left, length - frame.bottom,
                                  cross - frame.left - frame.right, frame.bottom)
                         : QRectF(0, length - frame.bottom, cross, frame.bottom));
    paintStrip(theme.surfaces.frameLeft, QRectF(0, 0, frame.left, length));
    paintStrip(theme.surfaces.frameRight, QRectF(cross - frame.right, 0, frame.right, length));
    painter.restore();

    const int banner = bannerHeight();
    if (theme.surfaces.top && banner > 0) {
        const QRectF target =
            horizontal ? QRectF(6 + frame.top, 6 + frame.left,
                                width() - 12 - frame.top - frame.bottom, banner)
                       : QRectF(6 + frame.left, 6 + frame.top,
                                width() - 12 - frame.left - frame.right, banner);
        paintStrip(theme.surfaces.top->surface, target);
    }
    painter.restore();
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
        if (next.bar.floating && next.bar.x == 0 && next.bar.y == 0) {
            // First enable with no saved position: start at the menu cursor
            // instead of the top-left corner. Re-enables keep the last dragged
            // position that was saved in config.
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
            persistPlacement();
    } else if (chosen == quit) {
        emit quitRequested();
    }
    event->accept();
}

} // namespace xerotop
