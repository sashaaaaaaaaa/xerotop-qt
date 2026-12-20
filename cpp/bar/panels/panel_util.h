// Small shared helpers for panel builders: the vertical panel container,
// label roles, the header row, and graph background derivation.

#pragma once

#include <optional>
#include <utility>

#include <QColor>
#include <QLabel>
#include <QString>
#include <QWidget>

#include "config.h"
#include "theme.h"

namespace xerotop {

struct PanelContext;
class ThemeAssets;

/// A label that elides its stored text to the available width and keeps the
/// full text in a tooltip. Long `top` process names and weather conditions use
/// it so they cannot force a panel wider than the bar at 100 px thickness.
/// QLabel with an inexpensive, paint-only text shadow (no graphics effect).
class ShadowLabel : public QLabel {
public:
    explicit ShadowLabel(const QString &text = {}, QWidget *parent = nullptr);
    void setTextShadow(const std::optional<ThemeTextShadow> &shadow);
protected:
    void paintEvent(QPaintEvent *event) override;
private:
    std::optional<ThemeTextShadow> m_shadow;
};

class ElidedLabel : public ShadowLabel {
public:
    explicit ElidedLabel(QWidget *parent = nullptr);

    /// Set the full text; the visible text is derived from the current width.
    void setFullText(const QString &text);
    QString fullText() const { return m_full; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void updateElision();

    QString m_full;
};

/// Icon label that prefers theme-pack artwork and falls back to its Nerd Font glyph.
class PanelIconLabel : public QLabel {
    Q_OBJECT

public:
    explicit PanelIconLabel(const QString &glyph, QWidget *parent = nullptr);
    void setTheme(const Theme &theme, ThemeAssets *assets, const std::string &kind);
    /// For slots with no glyph to fall back to: hidden unless the theme has
    /// artwork, and sized from `icon_width`. Call before `setTheme()`.
    void setArtworkOnly() { m_artworkOnly = true; }
    /// Whether the active theme supplies a readable image for this slot.
    bool hasArtwork() const { return m_hasArtwork; }
protected:
    void paintEvent(QPaintEvent *event) override;
private:
    ThemeAssets *m_assets = nullptr;
    std::optional<ThemeSurface> m_surface;
    bool m_artworkOnly = false;
    bool m_hasArtwork = false;
};

/// One net RX/TX activity indicator.
/// `auto` paints a four-frame GKrellM decal sprite when the theme provides one.
/// `dots`/`rect` draw small palette lamps (cyan/amber, muted when idle) so the
/// indicator works without image artwork. `off` hides it.
/// `transmit` selects tx instead of rx. The widget is placed from the theme's
/// `rx_led_*` / `tx_led_*` metrics and follows its parent panel's size.
class NetLedIndicator : public QWidget {
    Q_OBJECT

public:
    explicit NetLedIndicator(bool transmit, QWidget *parent = nullptr);

    static bool hasSurface(const Theme &theme, ThemeAssets *assets);
    void setTheme(const Theme &theme, ThemeAssets *assets);
    void setMode(NetLedMode mode);
    void setActive(bool active);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void place();
    void refresh();
    bool usesImage() const;
    bool painted() const;
    QColor activeColor() const;
    QColor inactiveColor() const;

    ThemeAssets *m_assets = nullptr;
    std::optional<ThemeSurface> m_surface;
    NetLedMode m_mode = NetLedMode::Auto;
    bool m_transmit = false;
    bool m_active = false;
    int m_x = 0;
    int m_y = 0;
    QColor m_rxColor;
    QColor m_txColor;
    QColor m_offColor;
};

/// A vertical panel container with the theme's inner padding and spacing. It
/// also paints the optional theme-pack panel surface and border behind its
/// contents; `BarWindow::restyle()` updates it in place.
class PanelFrame : public QWidget {
    Q_OBJECT

public:
    explicit PanelFrame(QWidget *parent = nullptr);

    void setTheme(const Theme &theme, ThemeAssets *assets, std::string panelKind = {});

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    ThemeAssets *m_assets = nullptr;
    std::optional<ThemeSurface> m_surface;
    std::string m_panelKind;
    int m_border = 0;
    QColor m_borderColor;
};

PanelFrame *panelBox(const ThemeMetrics &metrics = ThemeMetrics{});
/// Panel container resolved from the live context (metrics + pack surfaces).
PanelFrame *panelBox(const PanelContext &context);

QLabel *panelLabel(const QString &text, const char *role);
PanelIconLabel *panelIcon(const QString &glyph, const char *role,
                          const PanelContext &context);

/// An artwork-only icon for a panel heading. `parent` is required so that
/// showing it on a live theme change never opens a window of its own.
PanelIconLabel *headingIcon(const PanelContext &context, QWidget *parent);

/// `title` in a row behind the panel's heading icon.
QWidget *titleRow(QLabel *title, const PanelContext &context, bool showIcon);

QLabel *subLabel(const QString &text = {});

/// A header row: title on the left, value on the right. When `showLabel` is
/// false the row is hidden but the value label still updates. A theme's
/// `heading_position`/`heading_yoff` are applied when `theme` is supplied.
std::pair<QWidget *, QLabel *> headerRow(const QString &title, bool showLabel, int spacing = 2,
                                         const Theme *theme = nullptr);

/// Apply `heading_position`/`heading_yoff` to every row built by headerRow() or
/// titleRow() in place (no rebuild, so chart history survives a restyle).
void applyHeadingPlacement(QWidget *root, const Theme &theme);

/// Index just before the heading in a row, after any position spacer. Panel
/// icons are inserted there so the heading position still controls centring.
int headingInsertIndex(QWidget *row);

/// Theme graph fill: background colour at the configured opacity.
QColor graphBackground(const Theme &theme);

QString fontSizeKey(FontSize size);
QString textColorKey(TextColor color);

} // namespace xerotop
