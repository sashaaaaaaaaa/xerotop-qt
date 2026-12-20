#include "panel_util.h"

#include <algorithm>
#include <cstdint>

#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QSpacerItem>
#include <QPainter>
#include <QPaintEvent>
#include <QRadialGradient>
#include <QRectF>
#include <QResizeEvent>
#include <QStyle>
#include <QStyleOption>
#include <QVBoxLayout>

#include "../theme_assets.h"
#include "panel.h"

namespace xerotop {

ShadowLabel::ShadowLabel(const QString &text, QWidget *parent) : QLabel(text, parent) {
    setTextFormat(Qt::PlainText);
}

void ShadowLabel::setTextShadow(const std::optional<ThemeTextShadow> &shadow) {
    m_shadow = shadow;
    update();
}

void ShadowLabel::paintEvent(QPaintEvent *event) {
    if (m_shadow && !text().isEmpty()) {
        QPainter painter(this);
        QColor color(QString::fromStdString(m_shadow->color));
        if (color.isValid()) {
            painter.setFont(font());
            const QRect target = contentsRect().translated(m_shadow->x, m_shadow->y);
            painter.setPen(color);
            painter.drawText(target, alignment(), text());
        }
    }
    QLabel::paintEvent(event);
}

ElidedLabel::ElidedLabel(QWidget *parent) : ShadowLabel({}, parent) {
    setTextFormat(Qt::PlainText);
    setWordWrap(false);
    setMinimumWidth(0);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

void ElidedLabel::setFullText(const QString &text) {
    m_full = text;
    updateElision();
}

QSize ElidedLabel::sizeHint() const {
    // Ask for at most a readable name; the layout is free to give less (and the
    // label then elides) but a long process name must not widen the panel.
    const int width = std::min(180, QFontMetrics(font()).horizontalAdvance(m_full));
    const int height = QLabel::sizeHint().height();
    return QSize(std::max(1, width), height);
}

QSize ElidedLabel::minimumSizeHint() const { return QSize(0, QLabel::minimumSizeHint().height()); }

void ElidedLabel::resizeEvent(QResizeEvent *event) {
    QLabel::resizeEvent(event);
    updateElision();
}

void ElidedLabel::changeEvent(QEvent *event) {
    QLabel::changeEvent(event);
    // A theme/font edit changes the metrics; re-elide at the current width.
    if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
        updateElision();
}

void ElidedLabel::updateElision() {
    const int available = std::max(0, width() - contentsMargins().left() - contentsMargins().right());
    const QString shown =
        available > 0 ? fontMetrics().elidedText(m_full, Qt::ElideRight, available) : m_full;
    if (shown != text())
        QLabel::setText(shown);
    setToolTip(m_full);
}

PanelIconLabel::PanelIconLabel(const QString &glyph, QWidget *parent) : QLabel(glyph, parent) {
    setTextFormat(Qt::PlainText);
    setAlignment(Qt::AlignCenter);
}

void PanelIconLabel::setTheme(const Theme &theme, ThemeAssets *assets,
                              const std::string &kind) {
    m_assets = assets;
    const std::string resolvedKind = kind == "clock" ? "header" : kind;
    const auto it = theme.surfaces.panelIcons.find(resolvedKind);
    m_surface = it == theme.surfaces.panelIcons.end()
                    ? std::optional<ThemeSurface>{}
                    : std::optional<ThemeSurface>{it->second};
    m_hasArtwork = m_assets && m_surface && !m_assets->imageSize(*m_surface).isEmpty();
    if (m_artworkOnly) {
        const int side = theme.metrics.iconWidth > 0 ? theme.metrics.iconWidth : 24;
        setFixedSize(side, side);
        setHidden(!m_hasArtwork);
    }
    update();
}

void PanelIconLabel::paintEvent(QPaintEvent *event) {
    if (m_assets && m_surface) {
        QPainter painter(this);
        const QSize source = m_assets->imageSize(*m_surface);
        if (!source.isEmpty()) {
            QSize target = source;
            target.scale(size(), Qt::KeepAspectRatio);
            const QRectF targetRect(QPointF((width() - target.width()) / 2.0,
                                            (height() - target.height()) / 2.0),
                                   QSizeF(target));
            if (m_assets->paint(painter, targetRect, *m_surface))
                return;
        }
    }
    QLabel::paintEvent(event);
}

NetLedIndicator::NetLedIndicator(bool transmit, QWidget *parent)
    : QWidget(parent), m_transmit(transmit) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setObjectName(transmit ? QStringLiteral("net-led-tx") : QStringLiteral("net-led-rx"));
    if (parent)
        parent->installEventFilter(this);
}

bool NetLedIndicator::hasSurface(const Theme &theme, ThemeAssets *assets) {
    return assets && theme.surfaces.netLeds &&
           !assets->imageSize(*theme.surfaces.netLeds).isEmpty();
}

void NetLedIndicator::setTheme(const Theme &theme, ThemeAssets *assets) {
    m_assets = assets;
    m_surface = theme.surfaces.netLeds;
    m_x = m_transmit ? theme.metrics.txLedX : theme.metrics.rxLedX;
    m_y = m_transmit ? theme.metrics.txLedY : theme.metrics.rxLedY;
    const auto palette = theme.palette();
    m_rxColor = QColor::fromRgbF(palette.cyan.r, palette.cyan.g, palette.cyan.b, 1.0);
    m_txColor = QColor::fromRgbF(palette.amber.r, palette.amber.g, palette.amber.b, 1.0);
    m_offColor = QColor(QString::fromStdString(theme.muted));
    if (!m_offColor.isValid())
        m_offColor = QColor(120, 120, 120);
    m_offColor.setAlphaF(0.35);
    refresh();
}

void NetLedIndicator::setMode(NetLedMode mode) {
    if (m_mode == mode)
        return;
    m_mode = mode;
    refresh();
}

void NetLedIndicator::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    update();
}

bool NetLedIndicator::usesImage() const {
    return m_assets && m_surface && !m_assets->imageSize(*m_surface).isEmpty();
}

bool NetLedIndicator::painted() const {
    return m_mode == NetLedMode::Dots || m_mode == NetLedMode::Rect;
}

void NetLedIndicator::refresh() {
    const bool image = usesImage();
    const bool visible = m_mode != NetLedMode::Off && (painted() || (m_mode == NetLedMode::Auto && image));
    int width = 1;
    int height = 1;
    if (visible && !painted()) {
        const QSize source = m_assets->imageSize(*m_surface);
        const int frames = std::max(1, m_surface->frames);
        width = std::max(1, source.width());
        height = std::max(1, source.height() / frames);
    } else if (visible) {
        // Small, unobtrusive lamps. Rectangles are slightly wider for readability.
        width = (m_mode == NetLedMode::Rect) ? 8 : 6;
        height = (m_mode == NetLedMode::Rect) ? 4 : 6;
    }
    setFixedSize(width, height);
    setVisible(visible);
    place();
    update();
}

QColor NetLedIndicator::activeColor() const { return m_transmit ? m_txColor : m_rxColor; }

QColor NetLedIndicator::inactiveColor() const { return m_offColor; }

bool NetLedIndicator::eventFilter(QObject *watched, QEvent *event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize)
        place();
    return QWidget::eventFilter(watched, event);
}

void NetLedIndicator::paintEvent(QPaintEvent *) {
    if (isHidden())
        return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);

    if (m_mode != NetLedMode::Dots && m_mode != NetLedMode::Rect && usesImage()) {
        const int frame = m_transmit ? (m_active ? 3 : 2) : (m_active ? 1 : 0);
        m_assets->paintFrame(painter, rect(), *m_surface, frame);
        return;
    }
    if (!painted())
        return;

    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor base = m_active ? activeColor() : inactiveColor();
    QRadialGradient glow(box.center().x() - box.width() * 0.2,
                         box.center().y() - box.height() * 0.2,
                         std::max(box.width(), box.height()));
    QColor center = base.lighter(m_active ? 170 : 120);
    center.setAlphaF(m_active ? 1.0 : 0.7);
    glow.setColorAt(0.0, center);
    glow.setColorAt(1.0, base);

    painter.setPen(QColor(0, 0, 0, m_active ? 90 : 60));
    painter.setBrush(glow);
    if (m_mode == NetLedMode::Rect)
        painter.drawRoundedRect(box, 1.0, 1.0);
    else
        painter.drawEllipse(box);
}

void NetLedIndicator::place() {
    QWidget *panel = parentWidget();
    if (!panel)
        return;
    int x = 0;
    int y = 0;
    if (painted()) {
        // Keep painted lamps out of heading/value text: place them near the left
        // side, below the heading row, where the graph area begins.
        const int gap = 3;
        const int left = 6;
        y = 18;
        if (m_transmit)
            x = left + width() + gap;
        else
            x = left;
        // If the panel is very short, keep them inside.
        y = std::clamp(y, 0, std::max(0, panel->height() - height()));
    } else {
        x = m_x < 0 ? panel->width() - width() + m_x : m_x;
        y = std::clamp(m_y, 0, std::max(0, panel->height() - height()));
    }
    move(x, y);
    // Image decals are background art; keep them behind text. Painted lamps are
    // placed away from text but should remain visible above graph content.
    if (painted())
        raise();
    else
        lower();
}

PanelFrame::PanelFrame(QWidget *parent) : QWidget(parent) {}

void PanelFrame::setTheme(const Theme &theme, ThemeAssets *assets, std::string panelKind) {
    m_assets = assets;
    if (!panelKind.empty())
        m_panelKind = std::move(panelKind);
    m_surface.reset();
    const std::string resolvedKind = m_panelKind == "clock" ? "header" : m_panelKind;
    if (const auto it = theme.surfaces.panelByKind.find(resolvedKind);
        it != theme.surfaces.panelByKind.end())
        m_surface = it->second;
    else
        m_surface = theme.surfaces.panel;
    m_border = std::max(0, theme.metrics.panelBorder);
    if (!theme.panelBorderColor.empty()) {
        m_borderColor = QColor(QString::fromStdString(normalizeHex(theme.panelBorderColor)));
        m_borderColor.setAlphaF(std::clamp(theme.panelBorderOpacity, 0.0, 1.0));
    } else {
        m_borderColor = QColor(QString::fromStdString(normalizeHex(theme.muted)));
        m_borderColor.setAlphaF(0.5);
    }
    update();
}

void PanelFrame::paintEvent(QPaintEvent *) {
    QPainter painter(this);
    if (m_assets && m_surface)
        m_assets->paint(painter, QRectF(rect()), *m_surface);
    if (m_border > 0) {
        const double alpha = m_assets ? m_assets->opacityMultiplier() : 1.0;
        QColor border = m_borderColor;
        border.setAlphaF(std::clamp(m_borderColor.alphaF() * alpha, 0.0, 1.0));
        painter.setRenderHint(QPainter::Antialiasing, false);
        painter.setBrush(Qt::NoBrush);
        painter.setPen(QPen(border, m_border));
        const qreal inset = m_border / 2.0;
        painter.drawRect(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
    }
}

PanelFrame *panelBox(const ThemeMetrics &metrics) {
    auto *box = new PanelFrame;
    box->setProperty("role", "panel");
    auto *layout = new QVBoxLayout(box);
    layout->setContentsMargins(std::max(0, metrics.panelPadding), 0,
                               std::max(0, metrics.panelPadding), 0);
    layout->setSpacing(std::max(0, metrics.panelSpacing));
    return box;
}

PanelFrame *panelBox(const PanelContext &context) {
    PanelFrame *box = panelBox(context.theme.metrics);
    box->setTheme(context.theme, context.assets, context.panelKind);
    return box;
}

/// Position spacers are layout items, not widgets: adding widgets would insert
/// extra layout spacing into rows whose theme leaves the heading at its
/// historical left position. The pointer lives on the row so a restyle can
/// retune or remove the spacer in place, without rebuilding the row.
QSpacerItem *headingSpacer(QWidget *row, const char *key) {
    const QVariant value = row->property(key);
    if (!value.isValid())
        return nullptr;
    return reinterpret_cast<QSpacerItem *>(
        static_cast<std::uintptr_t>(value.toULongLong()));
}

void setHeadingSpacer(QWidget *row, const char *key, QSpacerItem *item) {
    if (item)
        row->setProperty(key, QVariant::fromValue(
                                  static_cast<qulonglong>(reinterpret_cast<std::uintptr_t>(item))));
    else
        row->setProperty(key, QVariant());
}

void removeHeadingSpacer(QWidget *row, QHBoxLayout *layout, const char *key) {
    if (QSpacerItem *item = headingSpacer(row, key)) {
        if (const int index = layout->indexOf(item); index >= 0)
            delete layout->takeAt(index);
        setHeadingSpacer(row, key, nullptr);
    }
}

QWidget *headingWidget(QWidget *row) {
    if (!row || !row->layout())
        return nullptr;
    for (int i = 0; i < row->layout()->count(); ++i) {
        if (auto *widget = row->layout()->itemAt(i)->widget();
            widget && widget->property("heading").toBool())
            return widget;
    }
    return nullptr;
}

QSpacerItem *ensureHeadingSpacer(QWidget *row, QHBoxLayout *layout, const char *key,
                                 int index) {
    if (QSpacerItem *item = headingSpacer(row, key))
        return item;
    // Expanding (not Fixed) is required for QBoxLayout::setStretch() to give
    // the spacer a share of the extra width.
    auto *item = new QSpacerItem(0, 0, QSizePolicy::Expanding, QSizePolicy::Minimum);
    layout->insertItem(index, item);
    setHeadingSpacer(row, key, item);
    return item;
}

QLabel *panelLabel(const QString &text, const char *role) {
    auto *label = new ShadowLabel(text);
    label->setProperty("role", role);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(false);
    return label;
}

PanelIconLabel *panelIcon(const QString &glyph, const char *role,
                          const PanelContext &context) {
    auto *label = new PanelIconLabel(glyph);
    label->setProperty("role", role);
    label->setProperty("panel-kind", QString::fromStdString(context.panelKind));
    label->setTheme(context.theme, context.assets, context.panelKind);
    return label;
}

PanelIconLabel *headingIcon(const PanelContext &context, QWidget *parent) {
    auto *label = new PanelIconLabel(QString(), parent);
    label->setProperty("role", "heading-icon");
    label->setProperty("panel-kind", QString::fromStdString(context.panelKind));
    label->setArtworkOnly();
    label->setTheme(context.theme, context.assets, context.panelKind);
    return label;
}

QWidget *titleRow(QLabel *title, const PanelContext &context, bool showIcon) {
    auto *row = new QWidget;
    row->setProperty("heading-row", true);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(std::max(0, context.theme.metrics.panelSpacing));
    if (showIcon)
        layout->addWidget(headingIcon(context, row), 0);
    title->setProperty("heading", true);
    layout->addWidget(title, 1);
    applyHeadingPlacement(row, context.theme);
    return row;
}

QLabel *subLabel(const QString &text) {
    auto *label = panelLabel(text, "sub");
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}

std::pair<QWidget *, QLabel *> headerRow(const QString &title, bool showLabel, int spacing,
                                         const Theme *theme) {
    auto *row = new QWidget;
    row->setProperty("heading-row", true);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(std::max(0, spacing));

    auto *name = panelLabel(title, "label");
    name->setProperty("heading", true);
    name->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    name->setMinimumWidth(0);
    layout->addWidget(name, 1);
    auto *value = panelLabel(QStringLiteral("--"), "value");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    layout->addWidget(value, 0);
    if (!showLabel)
        row->hide();
    applyHeadingPlacement(row, theme ? *theme : defaultTheme());
    return {row, value};
}

void applyHeadingPlacement(QWidget *root, const Theme &theme) {
    if (!root)
        return;
    const auto apply = [&theme](QWidget *row) {
        if (!row || !row->property("heading-row").toBool())
            return;
        auto *layout = qobject_cast<QHBoxLayout *>(row->layout());
        QWidget *heading = headingWidget(row);
        if (!layout || !heading)
            return;
        const int position = std::clamp(theme.headingPosition, 0, 100);
        const int yoff = std::clamp(theme.headingYoff, 0, 64);
        if (position == 0) {
            // No position spacer at the default: keep the historical row
            // (and its single label-to-value gap) byte-for-byte intact.
            removeHeadingSpacer(row, layout, "heading-before-item");
            removeHeadingSpacer(row, layout, "heading-after-item");
        } else {
            QSpacerItem *before =
                ensureHeadingSpacer(row, layout, "heading-before-item", layout->indexOf(heading));
            QSpacerItem *after =
                ensureHeadingSpacer(row, layout, "heading-after-item", layout->indexOf(heading) + 1);
            layout->setStretch(layout->indexOf(before), position);
            layout->setStretch(layout->indexOf(after), 100 - position);
        }
        layout->setContentsMargins(0, yoff, 0, 0);
        layout->invalidate();
    };
    apply(root);
    for (QWidget *row : root->findChildren<QWidget *>())
        apply(row);
}

int headingInsertIndex(QWidget *row) {
    auto *layout = row ? qobject_cast<QHBoxLayout *>(row->layout()) : nullptr;
    QWidget *heading = headingWidget(row);
    if (!layout || !heading)
        return 0;
    int index = layout->indexOf(heading);
    if (QSpacerItem *before = headingSpacer(row, "heading-before-item")) {
        if (const int beforeIndex = layout->indexOf(before); beforeIndex >= 0 && beforeIndex < index)
            index = beforeIndex + 1;
    }
    return index;
}

QColor graphBackground(const Theme &theme) {
    const auto [r, g, b] = parseHex(theme.graphBackground);
    QColor color(r, g, b);
    color.setAlphaF(std::clamp(theme.graphBackgroundOpacity, 0.0, 1.0));
    return color;
}

QString fontSizeKey(FontSize size) {
    switch (size) {
    case FontSize::Small: return QStringLiteral("s");
    case FontSize::Medium: return QStringLiteral("m");
    case FontSize::Large: return QStringLiteral("l");
    }
    return QStringLiteral("s");
}

QString textColorKey(TextColor color) {
    switch (color) {
    case TextColor::Muted: return QStringLiteral("muted");
    case TextColor::Label: return QStringLiteral("label");
    case TextColor::Value: return QStringLiteral("value");
    }
    return QStringLiteral("muted");
}

} // namespace xerotop
