#include "panel_util.h"

#include <algorithm>

#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QPainter>
#include <QPaintEvent>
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
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(std::max(0, context.theme.metrics.panelSpacing));
    if (showIcon)
        layout->addWidget(headingIcon(context, row));
    layout->addWidget(title, 1);
    return row;
}

QLabel *subLabel(const QString &text) {
    auto *label = panelLabel(text, "sub");
    label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    return label;
}

std::pair<QWidget *, QLabel *> headerRow(const QString &title, bool showLabel, int spacing) {
    auto *row = new QWidget;
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(std::max(0, spacing));

    auto *name = panelLabel(title, "label");
    name->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    name->setMinimumWidth(0);
    auto *value = panelLabel(QStringLiteral("--"), "value");
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    layout->addWidget(name, 1);
    layout->addWidget(value, 0);
    if (!showLabel)
        row->hide();
    return {row, value};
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
