// Loads and paints theme-pack image surfaces. Paths are confined to the
// resolved pack directory; anything missing or unsafe falls back to the
// palette-painted look (the callers always have a colour fallback).

#pragma once

#include <string>

#include <QHash>
#include <QPixmap>
#include <QString>

#include "theme.h"

class QPainter;
class QRectF;

namespace xerotop {

class ThemeAssets {
public:
    /// Point the cache at the theme's pack directory. Cached images are dropped
    /// when the directory changes; a flat/embedded theme has no assets and the
    /// cache simply goes unused.
    void setTheme(const Theme &theme);
    void clear();

    /// True when the surface names an image that exists inside the pack and
    /// decodes.
    bool has(const ThemeSurface &surface) const;
    QSize imageSize(const ThemeSurface &surface) const;

    /// Paint a surface into `rect` with its tile/stretch/nine-slice mode,
    /// opacity and tint. Returns false when nothing could be painted, so the
    /// caller can use its normal fill.
    bool paint(QPainter &painter, const QRectF &rect, const ThemeSurface &surface) const;

    /// Paint one horizontal frame of a sprite sheet, stretched into `rect`.
    bool paintFrame(QPainter &painter, const QRectF &rect, const ThemeSurface &surface,
                    int frame) const;
    /// Paint a sprite at its natural frame width and a caller-selected height.
    bool paintFrameAtFraction(QPainter &painter, double fraction, int trackWidth, int trackHeight,
                              const ThemeSurface &surface, int frame) const;

    /// Global opacity multiplier for themed artwork (config.bar.opacity). Text
    /// and graph strokes are painted by callers and are not affected.
    void setOpacityMultiplier(double opacity);
    double opacityMultiplier() const { return m_opacityMultiplier; }

    /// Resolved (tinted) pixmap for a surface, or null when unavailable.
    const QPixmap *pixmap(const ThemeSurface &surface) const;

    double effectiveOpacity(const ThemeSurface &surface) const;

private:
    const QPixmap *raw(const ThemeSurface &surface) const;
    const QPixmap *composed(const ThemeSurface &surface) const;
    QString resolve(const std::string &image) const;

    std::string m_assetDir;
    double m_opacityMultiplier = 1.0;
    /// image string -> canonical path (positive results only, so a missing
    /// asset can appear after it is dropped into the pack).
    mutable QHash<std::string, QString> m_paths;
    mutable QHash<QString, QPixmap> m_raw;
    mutable QHash<QString, QPixmap> m_composed;
};

} // namespace xerotop
