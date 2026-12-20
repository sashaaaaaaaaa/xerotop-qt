// The layer-shell bar surface. Owns the panel widgets, the central scheduler
// and the live-apply tiers. Layer-shell is attached to this window only (Qt 6.5
// per-window API), so the prefs window stays a normal xdg-toplevel.

#pragma once

#include <memory>
#include <vector>

#include <QMargins>
#include <QPoint>
#include <QSet>
#include <QSize>
#include <QWidget>

#include "bar_controller.h"
#include "panels/panel.h"
#include "platform/relative_pointer.h"
#include "scheduler.h"
#include "theme_assets.h"

class QBoxLayout;
class QContextMenuEvent;
class QMouseEvent;
class QPaintEvent;
class QScreen;

namespace xerotop {

class TaskbarHost;
class TrayHost;

class BarWindow : public QWidget {
    Q_OBJECT

public:
    explicit BarWindow(BarController *controller, QWidget *parent = nullptr);
    ~BarWindow() override;

    /// Configure layer-shell, then map the surface.
    void showBar();

    /// Full rebuild: styling, geometry and every panel (resets graph history).
    void apply();
    /// CSS/font only; panels and graph history survive.
    void restyle();
    /// Window geometry only; panels and graph history survive.
    void relayout();

    void requestPreferences();

    /// Persist `bar.floating`/`bar.x`/`bar.y` when they differ from the config
    /// on disk. Called after drags/toggles and again on application quit, so
    /// the mode you exit with is the mode the next launch reads.
    void persistPlacement();

    /// A compositor frame has presented the surface at the last requested
    /// floating position. Layer-shell never reports a position back, so the
    /// drag is paced by the window's frame-callback update request
    /// (QWindow::requestUpdate, not a widget paint): this advances the applied
    /// position and turns the newest pointer sample into one target. Public so
    /// tests can model compositor frames too.
    void dragPositionApplied();

signals:
    void preferencesRequested();
    void quitRequested();

protected:
    void contextMenuEvent(QContextMenuEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void onControllerChanged();
    void onTick();
    void clearPanels();
    void rebuildPanels();
    /// Tighten the gap between panels when the bar is too short for their
    /// natural size, so Qt does not squeeze (and clip) the panel contents.
    void updatePanelSpacing();
    /// Height of the theme's leading banner, or 0 when it does not fit.
    int bannerHeight() const;
    void updateFrameMargins();
    /// Re-measure width-dependent panel rows (sensors, meters, elided text).
    void refreshPanelLayouts();
    /// Re-apply theme metrics and graph/meter painting to existing widgets
    /// without rebuilding the panels (keeps graph history).
    void applyThemeStyles();
    /// Apply per-panel options that can change in place, such as moving a
    /// secondary reading over the graph.
    void applyPanelOptions();
    void applyChartScale(Panel &panel, const PanelConfig &pc, const BarConfig &bar);
    /// Apply the shell geometry. Returns true when the geometry changed.
    bool configureShell();
    QScreen *targetScreen() const;
    /// True when a widget under `pos` owns its left-clicks (buttons, tray
    /// icons, clickable meter rows) and must not start a drag.
    bool interactiveAt(const QPoint &pos) const;
    /// Keep a floating bar fully on its monitor.
    QPoint clampFloatingPosition(const QPoint &pos, const QSize &size) const;
    /// Layer-shell-qt chooses the output only when the surface is created. A
    /// compositor closes a layer surface when its output disappears, so an
    /// output change needs a fresh surface; hiding and showing the widget keeps
    /// the panels (and their graph history) intact.
    void reattachShell();
    /// Track screen geometry/refresh changes and force a shell reattach when
    /// the screen hosting the bar changes underneath us (DPMS, replug).
    void watchScreen(QScreen *screen);
    void onScreenTopologyChanged();

    BarController *m_controller = nullptr;
    QBoxLayout *m_layout = nullptr;
    std::vector<Panel> m_panels;
    PanelScheduler m_scheduler;
    /// Stable image-surface cache for the current theme pack.
    ThemeAssets m_assets;

    // Spawned lazily on the first taskbar/tray panel and kept for the process
    // lifetime, so live rebuilds never create a second Wayland listener or
    // StatusNotifier host.
    std::unique_ptr<TaskbarHost> m_taskbarHost;
    std::unique_ptr<TrayHost> m_trayHost;

    // Cached layer-shell state so the per-tick relayout doesn't spam the
    // compositor with identical requests.
    bool m_shellValid = false;
    int m_shellAnchors = 0;
    int m_shellLayer = -1;
    int m_shellZone = -1;
    QSize m_shellSize;
    QMargins m_shellMargins;
    QScreen *m_shellScreen = nullptr;
    quint64 m_screenGeneration = 0;
    quint64 m_shellScreenGeneration = 0;
    bool m_forceShellReattach = false;
    bool m_reattachPending = false;
    QSet<QScreen *> m_watchedScreens;

    // Free-floating drag state. The position is local until the release so a
    // drag does not bump the controller revision on every mouse move. The grab
    // point is surface-local: the compositor reports the pointer relative to
    // the moving surface, so it returns to the grab point as the bar follows.
    bool m_dragging = false;
    QPoint m_dragGrab;
    QPoint m_dragWindowStart;
    QSize m_dragSize;
    QPoint m_dragPosition;
    /// Freshest surface-local pointer position. Motion only records it; the
    /// target is derived once per frame, so a burst of events cannot each add
    /// a step against a surface that has not caught up yet.
    QPoint m_dragLocal;
    /// A pointer sample arrived since the last frame consumed one.
    bool m_dragDirty = false;
    /// Where the surface actually is: the position presented by the start of
    /// the current compositor frame. Drag targets are derived from this, not
    /// from the last requested position, so requests still in flight cannot
    /// accumulate into an overshoot.
    QPoint m_dragApplied;
    /// Position carried by the most recent margin request.
    QPoint m_dragCommitted;
    /// Window whose frame callbacks pace the drag, and the filter handle.
    QWindow *m_dragFrameWindow = nullptr;

    // Preferred input: relative pointer deltas (surface-position independent).
    // Falls back to surface-local mouse events when unavailable.
    RelativePointer m_relativePointer;
    bool m_dragUseRelative = false;
    double m_dragRelDx = 0.0;
    double m_dragRelDy = 0.0;
};

} // namespace xerotop
