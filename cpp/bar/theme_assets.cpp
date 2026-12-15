#include "theme_assets.h"

#include <algorithm>
#include <filesystem>

#include <QBrush>
#include <QColor>
#include <QPainter>
#include <QRectF>
#include <QTransform>

namespace xerotop {
namespace {

namespace fs = std::filesystem;

bool isInside(const fs::path &base, const fs::path &path) {
    auto baseIt = base.begin();
    auto pathIt = path.begin();
    for (; baseIt != base.end(); ++baseIt, ++pathIt) {
        if (pathIt == path.end() || *pathIt != *baseIt)
            return false;
    }
    return true;
}

void paintNineSlice(QPainter &painter, const QRectF &target, const QPixmap &source, int left,
                    int right, int top, int bottom) {
    const int width = source.width();
    const int height = source.height();
    const int l = std::clamp(left, 0, width / 2);
    const int r = std::clamp(right, 0, width / 2);
    const int t = std::clamp(top, 0, height / 2);
    const int b = std::clamp(bottom, 0, height / 2);
    if (l == 0 && r == 0 && t == 0 && b == 0) {
        painter.drawPixmap(target, source, QRectF(source.rect()));
        return;
    }

    const double txL = std::min<double>(l, target.width() / 2.0);
    const double txR = std::min<double>(r, target.width() / 2.0);
    const double tyT = std::min<double>(t, target.height() / 2.0);
    const double tyB = std::min<double>(b, target.height() / 2.0);
    const double srcX[4] = {0.0, static_cast<double>(l), static_cast<double>(width - r),
                            static_cast<double>(width)};
    const double srcY[4] = {0.0, static_cast<double>(t), static_cast<double>(height - b),
                            static_cast<double>(height)};
    const double dstX[4] = {target.left(), target.left() + txL, target.right() - txR,
                            target.right()};
    const double dstY[4] = {target.top(), target.top() + tyT, target.bottom() - tyB,
                            target.bottom()};

    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const QRectF sourceRect(srcX[column], srcY[row], srcX[column + 1] - srcX[column],
                                    srcY[row + 1] - srcY[row]);
            const QRectF targetRect(dstX[column], dstY[row], dstX[column + 1] - dstX[column],
                                    dstY[row + 1] - dstY[row]);
            if (sourceRect.isEmpty() || targetRect.isEmpty())
                continue;
            painter.drawPixmap(targetRect, source, sourceRect);
        }
    }
}

/// One frame of a sprite sheet, sliced along the surface's configured axis.
QRect spriteFrame(const QPixmap &source, const ThemeSurface &surface, int frame) {
    const int frames = std::max(1, surface.frames);
    const int index = std::clamp(frame, 0, frames - 1);
    if (surface.frameAxis == FrameAxis::Vertical) {
        const int frameHeight = std::max(1, source.height() / frames);
        QRect rect(0, index * frameHeight, source.width(), frameHeight);
        if (rect.y() + rect.height() > source.height())
            rect.setHeight(std::max(1, source.height() - rect.y()));
        return rect;
    }
    const int frameWidth = std::max(1, source.width() / frames);
    QRect rect(index * frameWidth, 0, frameWidth, source.height());
    if (rect.x() + rect.width() > source.width())
        rect.setWidth(std::max(1, source.width() - rect.x()));
    return rect;
}

} // namespace

void ThemeAssets::setTheme(const Theme &theme) {
    if (theme.assetDir == m_assetDir)
        return;
    m_assetDir = theme.assetDir;
    clear();
}

void ThemeAssets::clear() {
    m_raw.clear();
    m_composed.clear();
    m_paths.clear();
}

void ThemeAssets::setOpacityMultiplier(double opacity) {
    m_opacityMultiplier = std::clamp(opacity, 0.0, 1.0);
}

double ThemeAssets::effectiveOpacity(const ThemeSurface &surface) const {
    return std::clamp(surface.opacity, 0.0, 1.0) * m_opacityMultiplier;
}

QString ThemeAssets::resolve(const std::string &image) const {
    if (m_assetDir.empty() || image.empty())
        return {};
    if (auto it = m_paths.constFind(image); it != m_paths.constEnd())
        return *it;

    QString resolved;
    std::error_code error;
    const fs::path base = fs::weakly_canonical(fs::path(m_assetDir), error);
    if (!error) {
        const fs::path relative(image);
        bool safe = !relative.is_absolute();
        for (const fs::path &part : relative) {
            if (part == "..")
                safe = false;
        }
        if (safe) {
            // weakly_canonical resolves symlinks, so a link that escapes the
            // pack is rejected by the prefix check rather than followed.
            const fs::path full = fs::weakly_canonical(base / relative, error);
            if (!error && fs::is_regular_file(full, error) && isInside(base, full))
                resolved = QString::fromStdString(full.string());
        }
    }
    if (!resolved.isEmpty())
        m_paths.insert(image, resolved);
    return resolved;
}

const QPixmap *ThemeAssets::raw(const ThemeSurface &surface) const {
    const QString path = resolve(surface.image);
    if (path.isEmpty())
        return nullptr;

    auto it = m_raw.constFind(path);
    if (it == m_raw.constEnd()) {
        it = m_raw.insert(path, QPixmap(path));
    }
    if (it->isNull())
        return nullptr;
    return &*it;
}

const QPixmap *ThemeAssets::pixmap(const ThemeSurface &surface) const { return composed(surface); }

const QPixmap *ThemeAssets::composed(const ThemeSurface &surface) const {
    const QPixmap *source = raw(surface);
    if (!source)
        return nullptr;
    if (surface.tintOpacity <= 0.0)
        return source;

    const QString key = resolve(surface.image) + QLatin1Char('|') +
                        QString::fromStdString(surface.tint) + QLatin1Char('|') +
                        QString::number(surface.tintOpacity);

    auto it = m_composed.constFind(key);
    if (it == m_composed.constEnd()) {
        QPixmap copy = *source;
        QPainter painter(&copy);
        painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
        QColor tint(QString::fromStdString(surface.tint));
        if (!tint.isValid())
            tint = QColor(0, 0, 0);
        tint.setAlphaF(std::clamp(surface.tintOpacity, 0.0, 1.0));
        painter.fillRect(copy.rect(), tint);
        painter.end();
        it = m_composed.insert(key, copy);
    }
    return &*it;
}

bool ThemeAssets::has(const ThemeSurface &surface) const { return composed(surface) != nullptr; }

QSize ThemeAssets::imageSize(const ThemeSurface &surface) const {
    const QPixmap *source = raw(surface);
    return source ? source->size() : QSize();
}

bool ThemeAssets::paint(QPainter &painter, const QRectF &rect,
                        const ThemeSurface &surface) const {
    const QPixmap *source = composed(surface);
    if (!source)
        return false;
    const double opacity = effectiveOpacity(surface);
    if (opacity <= 0.0 || rect.isEmpty())
        return false;

    painter.save();
    painter.setOpacity(painter.opacity() * opacity);
    switch (surface.mode) {
    case SurfaceMode::Stretch:
        painter.drawPixmap(rect, *source, QRectF(source->rect()));
        break;
    case SurfaceMode::Tile: {
        QBrush brush(*source);
        brush.setTransform(QTransform::fromTranslate(rect.left(), rect.top()));
        painter.fillRect(rect, brush);
        break;
    }
    case SurfaceMode::NineSlice:
        paintNineSlice(painter, rect, *source,
                       surface.sliceLeft >= 0 ? surface.sliceLeft : surface.slice,
                       surface.sliceRight >= 0 ? surface.sliceRight : surface.slice,
                       surface.sliceTop >= 0 ? surface.sliceTop : surface.slice,
                       surface.sliceBottom >= 0 ? surface.sliceBottom : surface.slice);
        break;
    }
    painter.restore();
    return true;
}

bool ThemeAssets::paintFrame(QPainter &painter, const QRectF &rect, const ThemeSurface &surface,
                             int frame) const {
    const QPixmap *source = composed(surface);
    if (!source || rect.isEmpty())
        return false;

    const QRect sourceRect = spriteFrame(*source, surface, frame);
    if (sourceRect.width() <= 0 || sourceRect.height() <= 0)
        return false;

    const double opacity = effectiveOpacity(surface);
    if (opacity <= 0.0)
        return true;

    painter.save();
    painter.setOpacity(painter.opacity() * opacity);
    painter.drawPixmap(rect, *source, QRectF(sourceRect));
    painter.restore();
    return true;
}

bool ThemeAssets::paintFrameAtFraction(QPainter &painter, double fraction, int trackWidth,
                                        int trackHeight, const ThemeSurface &surface,
                                        int frame) const {
    const QPixmap *source = composed(surface);
    if (!source || trackHeight <= 0 || trackWidth <= 0)
        return false;
    const QRect sourceRect = spriteFrame(*source, surface, frame);
    if (sourceRect.width() <= 0 || sourceRect.height() <= 0)
        return false;
    const double opacity = effectiveOpacity(surface);
    if (opacity <= 0.0)
        return true;

    painter.save();
    painter.setOpacity(painter.opacity() * opacity);
    // Historical xerotop packs shrink the notch to two thirds; GKrellM krells
    // are already slim, so their vertical frames keep their natural height.
    const int height =
        surface.frameAxis == FrameAxis::Vertical
            ? std::min(trackHeight, sourceRect.height())
            : std::min(trackHeight, std::max(1, static_cast<int>(
                                                   std::lround(sourceRect.height() * 2.0 / 3.0))));
    const double x =
        std::clamp(fraction, 0.0, 1.0) * std::max(0, trackWidth - sourceRect.width());
    const double y = (trackHeight - height) / 2.0;
    painter.drawPixmap(QRectF(x, y, sourceRect.width(), height), *source, QRectF(sourceRect));
    painter.restore();
    return true;
}

} // namespace xerotop
