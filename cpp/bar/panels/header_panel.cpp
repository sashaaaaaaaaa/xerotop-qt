#include "header_panel.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <functional>
#include <initializer_list>

#include <QEvent>
#include <QFile>
#include <QFontMetrics>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QProcess>
#include <QResizeEvent>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include "header.h" // shared glyph table / default header buttons
#include "panel_util.h"

namespace xerotop {
namespace {

QLabel *panelLabel(const char *role, const QString &text = {}) {
    auto *label = new ShadowLabel(text);
    label->setProperty("role", role);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(false);
    return label;
}

QVBoxLayout *panelLayout(QWidget *box) {
    return qobject_cast<QVBoxLayout *>(box->layout());
}

void runCommand(const QString &command) {
    if (command.isEmpty())
        return;
    QProcess::startDetached(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), command});
}

QString readProcFile(const char *path) {
    QFile file(QString::fromLatin1(path));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(file.readAll()).trimmed();
}

using LiveConfig = std::function<const Config &()>;

Actions liveActions(const LiveConfig &liveConfig) {
    return liveConfig ? liveConfig().actions : Actions{};
}

/// GTK sizes a header glyph button as the glyph advance plus the 4 px CSS
/// padding on each side. QToolButton's style adds roughly 13 px more, which on
/// the narrow bar pushes the power/lock glyphs up against the centred clock.
/// Size it like GTK so the buttons stay a little further out.
///
/// `setPadding` trims the padding for the narrow gutter layout, where every
/// pixel saved on the buttons goes to the clock. The gutter retries with a
/// tighter padding when the normal compact width cannot fit the smallest
/// readable clock.
class HeaderGlyphButton : public QToolButton {
public:
    using QToolButton::QToolButton;

    void setAccentColor(const QString &color) {
        m_accent = color.isEmpty() ? QString() : QStringLiteral("color: %1;").arg(color);
        updateStyleSheet();
    }

    void setPadding(int extra) {
        if (m_extra == extra)
            return;
        m_extra = extra;
        updateStyleSheet();
        updateGeometry();
    }

    QSize sizeHint() const override {
        const QSize base = QToolButton::sizeHint();
        return QSize(fontMetrics().horizontalAdvance(text()) + m_extra, base.height());
    }
    QSize minimumSizeHint() const override { return sizeHint(); }

private:
    /// Keep the stylesheet's horizontal padding in step with the reduced
    /// width. A width narrower than glyph + 2*padding would clip the glyph to
    /// the contents rect, which is what made the gutter icons lose their left
    /// edge.
    void updateStyleSheet() {
        const int side = std::max(0, m_extra / 2);
        setStyleSheet(m_accent + QStringLiteral("padding: 0 %1px;").arg(side));
    }

    QString m_accent;
    int m_extra = 8;
};

HeaderGlyphButton *headerButton(const HeaderButton &button, const LiveConfig &liveConfig) {
    auto *btn = new HeaderGlyphButton;
    btn->setProperty("role", "hbtn");
    btn->setProperty("interactive", true);
    btn->setAutoRaise(true);
    btn->setCursor(Qt::PointingHandCursor);
    btn->setToolButtonStyle(Qt::ToolButtonTextOnly);

    const std::string glyph = button.icon.empty() ? defaultGlyph(button.command) : button.icon;
    btn->setText(QString::fromStdString(glyph));
    if (!button.color.empty()) {
        btn->setAccentColor(QString::fromStdString(normalizeHex(button.color)));
    }

    // Commands are read live at click time, so a command-only header edit takes
    // effect without rebuilding panels (graph history survives). Glyph/color
    // edits still require a full rebuild, matching the Rust apply tiers.
    const LiveConfig live = liveConfig;
    const HeaderSlot slot = button.slot;
    const std::string fallback = button.command;
    const auto resolveCommand = [live, slot, fallback]() -> std::string {
        if (!live)
            return fallback;
        const Config &cfg = live();
        const std::vector<HeaderButton> buttons =
            cfg.header.empty() ? defaultHeaderButtons(cfg.actions) : cfg.header;
        for (const HeaderButton &candidate : buttons) {
            if (candidate.slot == slot &&
                (!candidate.icon.empty() || !candidate.command.empty()))
                return candidate.command;
        }
        return fallback;
    };

    QObject::connect(btn, &QToolButton::clicked, btn, [btn, live, resolveCommand] {
        const std::string command = resolveCommand();
        if (command == HEADER_MENU) {
            QMenu menu(btn);
            const Actions actions = liveActions(live);
            const auto add = [&menu](const QString &label, const std::string &cmd) {
                QAction *action = menu.addAction(label);
                QObject::connect(action, &QAction::triggered, &menu,
                                 [cmd] { runCommand(QString::fromStdString(cmd)); });
            };
            add(QStringLiteral("Logout"), actions.logout);
            add(QStringLiteral("Reboot"), actions.reboot);
            add(QStringLiteral("Shutdown"), actions.shutdown);
            menu.exec(btn->mapToGlobal(QPoint(0, btn->height())));
        } else {
            runCommand(QString::fromStdString(command));
        }
    });
    return btn;
}

std::optional<HeaderButton> slotButton(const std::vector<HeaderButton> &buttons,
                                       HeaderSlot slot) {
    for (const HeaderButton &button : buttons) {
        if (button.slot == slot && (!button.icon.empty() || !button.command.empty()))
            return button;
    }
    return std::nullopt;
}

/// How the header arranges the clock, date and action buttons. The bar is only
/// as wide as its thickness, so the layout collapses in stages as it narrows:
///
///   Inline  - GTK-style three-column rows: power/lock beside the clock.
///   Gutter  - actions stack in a right-hand column (one per row) and the
///             clock/date stay centred in the remaining width. This is the
///             intended 100 px mode: it keeps the header two rows tall.
///   Actions - actions get their own row below the date. Only used when even
///             the gutter cannot fit the clock at its smallest readable size.
enum class HeaderMode { Inline, Gutter, Actions };

QString headerModeName(HeaderMode mode) {
    switch (mode) {
    case HeaderMode::Inline: return QStringLiteral("inline");
    case HeaderMode::Gutter: return QStringLiteral("gutter");
    case HeaderMode::Actions: return QStringLiteral("actions");
    }
    return QStringLiteral("inline");
}

int auxWidth(const QWidget *widget) { return widget ? widget->sizeHint().width() : 0; }

/// The header's clock/date block. It owns the time/date widgets, the optional
/// host/kernel labels and the action buttons, and places them by hand so it can
/// switch between the three modes without reparenting or rebuilding the panel.
///
/// A custom widget (rather than nested layouts) is deliberate: resizing only
/// moves widgets, so the clock keeps ticking and panel graph history is never
/// touched. `sizeHint()` reports the height of the current mode, which is what
/// the outer panel layout and the bar's panel-spacing calculation read.
class HeaderArea : public QWidget {
public:
    using FontSizes = std::array<int, 3>; // small, normal, large

    explicit HeaderArea(QWidget *parent = nullptr) : QWidget(parent) {
        setObjectName(QStringLiteral("headerArea"));
        setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        setProperty("headerMode", headerModeName(HeaderMode::Inline));
    }

    void setRows(QWidget *timeWidget, QWidget *dateHost, QLabel *time, QLabel *ampm,
                 QGridLayout *dateLayout) {
        m_timeWidget = timeWidget;
        m_dateHost = dateHost;
        m_time = time;
        m_ampm = ampm;
        m_dateLayout = dateLayout;
        m_timeLayout = qobject_cast<QHBoxLayout *>(timeWidget ? timeWidget->layout() : nullptr);
        adopt({timeWidget, dateHost});
    }

    void setButtons(HeaderGlyphButton *timeLeft, HeaderGlyphButton *timeRight,
                    HeaderGlyphButton *dateLeft, HeaderGlyphButton *dateRight) {
        m_timeLeft = timeLeft;
        m_timeRight = timeRight;
        m_dateLeft = dateLeft;
        m_dateRight = dateRight;
        adopt({timeLeft, timeRight, dateLeft, dateRight});
    }

    void setAuxRows(QWidget *hostRow, QWidget *kernelRow, bool hostAbove) {
        m_hostRow = hostRow;
        m_kernelRow = kernelRow;
        m_hostAbove = hostAbove;
        adopt({hostRow, kernelRow});
    }

    void setFontSizes(std::function<FontSizes()> sizes) { m_fontSizes = std::move(sizes); }

    /// Re-measure after the clock/date text changes (the date labels are
    /// recreated every tick).
    void refresh() { relayout(); }

    QSize sizeHint() const override { return m_sizeHint; }
    QSize minimumSizeHint() const override { return QSize(0, m_sizeHint.height()); }

protected:
    void resizeEvent(QResizeEvent *event) override {
        QWidget::resizeEvent(event);
        relayout();
    }

    void changeEvent(QEvent *event) override {
        // A theme/font edit re-polishes the labels after the root stylesheet is
        // replaced; re-measure once the event loop has settled.
        if (event->type() == QEvent::StyleChange || event->type() == QEvent::FontChange) {
            if (!m_relayoutQueued) {
                m_relayoutQueued = true;
                QTimer::singleShot(0, this, [this] {
                    m_relayoutQueued = false;
                    relayout();
                });
            }
        }
        QWidget::changeEvent(event);
    }

private:
    struct Row {
        QWidget *widget = nullptr;
        int height = 0;
        bool time = false;
        bool date = false;
    };

    void adopt(std::initializer_list<QWidget *> widgets) {
        for (QWidget *widget : widgets) {
            if (widget && widget->parentWidget() != this)
                widget->setParent(this);
        }
    }

    QList<HeaderGlyphButton *> actionButtons() const {
        QList<HeaderGlyphButton *> list;
        for (HeaderGlyphButton *button : {m_timeLeft, m_timeRight, m_dateLeft, m_dateRight}) {
            if (button)
                list.append(button);
        }
        return list;
    }

    int buttonWidthExtra(const HeaderGlyphButton *button, int extra) const {
        return button ? button->fontMetrics().horizontalAdvance(button->text()) + extra : 0;
    }

    int buttonWidth(const HeaderGlyphButton *button) const {
        return button ? button->sizeHint().width() : 0;
    }

    int buttonHeight() const {
        int height = 0;
        for (const HeaderGlyphButton *button : {m_timeLeft, m_timeRight, m_dateLeft, m_dateRight}) {
            if (button)
                height = std::max(height, button->sizeHint().height());
        }
        return height;
    }

    /// Width of the time block at a candidate clock size. Measuring with the
    /// label font keeps the decision independent of when the layout runs.
    int clockWidth(int px, int timeSpacing) const {
        if (!m_time)
            return 0;
        QFont timeFont = m_time->font();
        timeFont.setPixelSize(std::clamp(px, 4, 96));
        const QString timeText =
            m_time->text().isEmpty() ? QStringLiteral("--:--") : m_time->text();
        int width = QFontMetrics(timeFont).horizontalAdvance(timeText);
        if (m_ampm && !m_ampm->text().isEmpty()) {
            QFont ampmFont = m_ampm->font();
            width += timeSpacing + QFontMetrics(ampmFont).horizontalAdvance(m_ampm->text());
        }
        return width;
    }

    int dateWidth(int spacing) {
        if (!m_dateHost || !m_dateLayout)
            return 0;
        if (m_dateLayout->spacing() != spacing) {
            m_dateLayout->setSpacing(spacing);
            m_dateLayout->invalidate();
            m_dateHost->updateGeometry();
        }
        return m_dateHost->sizeHint().width();
    }

    void applyClockFont(int px) {
        if (!m_time || m_appliedClockPx == px)
            return;
        m_appliedClockPx = px;
        // Only the size lives inline; family/weight/colour still come from the
        // bar stylesheet. Setting the whole stylesheet would lose those.
        m_time->setStyleSheet(QStringLiteral("font-size: %1px;").arg(px));
        m_time->ensurePolished();
        m_time->updateGeometry();
    }

    void applyDensity(HeaderMode mode, bool tightGutter) {
        const bool inlineMode = mode == HeaderMode::Inline;
        const int padding = inlineMode ? 8 : (tightGutter ? 2 : 5);
        for (HeaderGlyphButton *button : {m_timeLeft, m_timeRight, m_dateLeft, m_dateRight}) {
            if (button)
                button->setPadding(padding);
        }
        if (m_timeLayout)
            m_timeLayout->setSpacing(inlineMode ? 3 : 2);
        if (m_dateLayout)
            m_dateLayout->setSpacing(inlineMode ? 4 : 2);
    }

    void relayout() {
        if (m_fontSizes) {
            const FontSizes sizes = m_fontSizes();
            m_small = std::clamp(sizes[0], 4, 96);
            m_normal = std::clamp(sizes[1], 4, 96);
            m_large = std::clamp(sizes[2], 4, 96);
        }

        if (!m_timeWidget || !m_dateHost) {
            m_sizeHint = QSize();
            return;
        }

        const int measuredWidth = width();
        // Never shrink the clock more than a few pixels below the theme's large
        // size: a tiny clock is worse than giving the actions their own row.
        // The floor still respects the small font and the normal font + 2.
        const int floorPx =
            std::min(m_large, std::max({m_small, m_normal + 2, m_large - 4}));

        // --- Inline: the existing three-column layout -----------------------
        const int inlineGap = 4;
        const int inlineClock = clockWidth(m_large, 3);
        const int timeLeftW = buttonWidthExtra(m_timeLeft, 8);
        const int timeRightW = buttonWidthExtra(m_timeRight, 8);
        const int dateLeftW = buttonWidthExtra(m_dateLeft, 8);
        const int dateRightW = buttonWidthExtra(m_dateRight, 8);
        const int inlineTimeWidth =
            timeLeftW + (timeLeftW ? inlineGap : 0) + inlineClock +
            (timeRightW ? inlineGap : 0) + timeRightW;
        const int inlineDateWidth =
            dateLeftW + (dateLeftW ? inlineGap : 0) + dateWidth(4) +
            (dateRightW ? inlineGap : 0) + dateRightW;
        const int naturalWidth = std::max({inlineTimeWidth, inlineDateWidth,
                                           auxWidth(m_hostRow), auxWidth(m_kernelRow), 1});

        HeaderMode mode = HeaderMode::Inline;
        int clockPx = m_large;
        bool tightGutter = false;
        if (measuredWidth > 0 &&
            (inlineTimeWidth > measuredWidth || inlineDateWidth > measuredWidth)) {
            // --- Gutter: one action column at the right edge ----------------
            // Try the normal compact buttons first, then a tighter padding:
            // at 100 px the default FiraCode metrics leave the clock a few
            // pixels short of the floor, and a snug button beats a third row.
            const auto gutterFits = [&](int extra, int gap, int *clockOut) {
                const int gutterWidth = std::max({buttonWidthExtra(m_timeLeft, extra),
                                                  buttonWidthExtra(m_timeRight, extra),
                                                  buttonWidthExtra(m_dateLeft, extra),
                                                  buttonWidthExtra(m_dateRight, extra)});
                const int contentWidth =
                    measuredWidth - (gutterWidth > 0 ? gutterWidth + gap : 0);
                for (int px = m_large; px >= floorPx; --px) {
                    if (clockWidth(px, 2) <= contentWidth) {
                        if (dateWidth(2) <= contentWidth) {
                            *clockOut = px;
                            return true;
                        }
                        return false;
                    }
                }
                return false;
            };
            int candidate = -1;
            if (gutterFits(5, 2, &candidate)) {
                mode = HeaderMode::Gutter;
                clockPx = candidate;
            } else if (gutterFits(2, 0, &candidate)) {
                mode = HeaderMode::Gutter;
                clockPx = candidate;
                tightGutter = true;
            } else {
                // --- Actions: buttons get their own row below the date ------
                int full = -1;
                for (int px = m_large; px >= floorPx; --px) {
                    if (clockWidth(px, 2) <= measuredWidth) {
                        full = px;
                        break;
                    }
                }
                mode = HeaderMode::Actions;
                clockPx = full >= 0 ? full : floorPx;
            }
        }

        applyClockFont(clockPx);
        applyDensity(mode, tightGutter);

        // --- Row order and heights ------------------------------------------
        const int buttonH = buttonHeight();
        const int timeHeight =
            std::max(buttonH, m_timeWidget ? m_timeWidget->sizeHint().height() : 0);
        const int dateHeight =
            std::max(buttonH, m_dateHost ? m_dateHost->sizeHint().height() : 0);

        QList<Row> rows;
        const auto addAux = [&] {
            if (m_hostRow)
                rows.append({m_hostRow, std::max(1, m_hostRow->sizeHint().height()), false,
                             false});
            if (m_kernelRow)
                rows.append({m_kernelRow, std::max(1, m_kernelRow->sizeHint().height()), false,
                             false});
        };
        if (m_hostAbove)
            addAux();
        rows.append({m_timeWidget, timeHeight, true, false});
        rows.append({m_dateHost, dateHeight, false, true});
        if (!m_hostAbove)
            addAux();

        constexpr int rowSpacing = 2;
        int contentHeight = 0;
        for (const Row &row : rows)
            contentHeight += row.height;
        contentHeight += rowSpacing * std::max(0, static_cast<int>(rows.size()) - 1);

        const QList<HeaderGlyphButton *> actions = actionButtons();
        int totalHeight = contentHeight;
        if (mode == HeaderMode::Gutter) {
            const int extraRows = std::max(0, static_cast<int>(actions.size()) - 2);
            totalHeight += extraRows * (buttonH + rowSpacing);
        } else if (mode == HeaderMode::Actions) {
            totalHeight += rowSpacing + buttonH;
        }

        const QSize hint(naturalWidth, totalHeight);
        if (hint != m_sizeHint) {
            m_sizeHint = hint;
            updateGeometry();
        }
        if (property("headerMode").toString() != headerModeName(mode))
            setProperty("headerMode", headerModeName(mode));
        setProperty("clockPx", clockPx);

        // --- Geometry -------------------------------------------------------
        const int w = measuredWidth > 0 ? measuredWidth : naturalWidth;
        int contentWidth = w;
        if (mode == HeaderMode::Gutter) {
            const int gutterWidth =
                std::max({buttonWidth(m_timeLeft), buttonWidth(m_timeRight),
                          buttonWidth(m_dateLeft), buttonWidth(m_dateRight)});
            contentWidth = std::max(0, w - (gutterWidth > 0 ? gutterWidth + 2 : 0));
        }

        QRect timeRect;
        QRect dateRect;
        int y = 0;
        for (const Row &row : rows) {
            QRect rect(0, y, contentWidth, row.height);
            if (row.time) {
                timeRect = rect;
                const QSize hint = m_timeWidget->sizeHint();
                m_timeWidget->setGeometry((contentWidth - hint.width()) / 2,
                                          y + (row.height - hint.height()) / 2, hint.width(),
                                          hint.height());
            } else if (row.date) {
                dateRect = rect;
                const QSize hint = m_dateHost->sizeHint();
                m_dateHost->setGeometry((contentWidth - hint.width()) / 2,
                                        y + (row.height - hint.height()) / 2, hint.width(),
                                        hint.height());
            } else {
                row.widget->setGeometry(0, y, contentWidth, row.height);
            }
            y += row.height + rowSpacing;
        }

        const auto placeAtLeft = [&](HeaderGlyphButton *button, const QRect &row) {
            if (!button)
                return;
            const QSize hint = button->sizeHint();
            button->setGeometry(0, row.y() + (row.height() - hint.height()) / 2, hint.width(),
                                hint.height());
        };
        const auto placeAtRight = [&](HeaderGlyphButton *button, const QRect &row) {
            if (!button)
                return;
            const QSize hint = button->sizeHint();
            button->setGeometry(w - hint.width(),
                                row.y() + (row.height() - hint.height()) / 2, hint.width(),
                                hint.height());
        };

        switch (mode) {
        case HeaderMode::Inline:
            placeAtLeft(m_timeLeft, timeRect);
            placeAtRight(m_timeRight, timeRect);
            placeAtLeft(m_dateLeft, dateRect);
            placeAtRight(m_dateRight, dateRect);
            break;
        case HeaderMode::Gutter: {
            const QList<QRect> primary{timeRect, dateRect};
            for (int i = 0; i < actions.size(); ++i) {
                if (i < primary.size()) {
                    placeAtRight(actions.at(i), primary.at(i));
                } else {
                    const QRect row(0, y, w, buttonH);
                    placeAtRight(actions.at(i), row);
                    y += buttonH + rowSpacing;
                }
            }
            break;
        }
        case HeaderMode::Actions: {
            int total = 0;
            for (const HeaderGlyphButton *button : actions) {
                if (button)
                    total += button->sizeHint().width();
            }
            total += std::max(0, static_cast<int>(actions.size()) - 1) * 2;
            int x = std::max(0, (w - total) / 2);
            for (HeaderGlyphButton *button : actions) {
                const QSize hint = button->sizeHint();
                button->setGeometry(x, y + (buttonH - hint.height()) / 2, hint.width(),
                                    hint.height());
                x += hint.width() + 2;
            }
            break;
        }
        }
    }

    QWidget *m_timeWidget = nullptr;
    QWidget *m_dateHost = nullptr;
    QLabel *m_time = nullptr;
    QLabel *m_ampm = nullptr;
    QGridLayout *m_dateLayout = nullptr;
    QHBoxLayout *m_timeLayout = nullptr;
    HeaderGlyphButton *m_timeLeft = nullptr;
    HeaderGlyphButton *m_timeRight = nullptr;
    HeaderGlyphButton *m_dateLeft = nullptr;
    HeaderGlyphButton *m_dateRight = nullptr;
    QWidget *m_hostRow = nullptr;
    QWidget *m_kernelRow = nullptr;
    bool m_hostAbove = true;
    std::function<FontSizes()> m_fontSizes;
    int m_small = 10;
    int m_normal = 12;
    int m_large = 18;
    int m_appliedClockPx = -1;
    QSize m_sizeHint;
    bool m_relayoutQueued = false;
};

struct ClockWidgets {
    HeaderArea *area = nullptr;
    QLabel *time = nullptr;
    QLabel *ampm = nullptr;
    QGridLayout *dateLayout = nullptr;
};

/// The config keeps Rust/GLib strftime formats (`%I:%M %p`, `%a %d %b`).
/// Qt's QDateTime::toString uses a different mini-language, so format with the
/// C library to preserve the documented schema.
///
/// GLib renders `%p` as uppercase `AM`/`PM` regardless of `LC_TIME`, while
/// glibc's strftime returns the locale's lowercase `am`/`pm` (en_GB). Emit the
/// GLib spelling ourselves so the clock matches the original bar.
QString formatLocalTime(const QString &format) {
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    if (!localtime_r(&now, &local))
        return {};

    QString result;
    QString chunk;
    const auto flush = [&] {
        if (chunk.isEmpty())
            return;
        std::array<char, 512> buffer{};
        const QByteArray pattern = chunk.toUtf8();
        const std::size_t length =
            std::strftime(buffer.data(), buffer.size(), pattern.constData(), &local);
        if (length != 0)
            result += QString::fromUtf8(buffer.data(), static_cast<qsizetype>(length));
        chunk.clear();
    };

    for (qsizetype i = 0; i < format.size(); ++i) {
        if (format.at(i) == QLatin1Char('%') && i + 1 < format.size()) {
            const QChar directive = format.at(i + 1);
            if (directive == QLatin1Char('p')) {
                flush();
                result += local.tm_hour < 12 ? QStringLiteral("AM") : QStringLiteral("PM");
                ++i;
                continue;
            }
            chunk += format.at(i);
            chunk += directive;
            ++i;
            continue;
        }
        chunk += format.at(i);
    }
    flush();
    return result;
}

void setClockTime(QLabel *time, QLabel *ampm, const QString &format) {
    const QString text = formatLocalTime(format).trimmed();
    const int split = text.lastIndexOf(QLatin1Char(' '));
    if (split > 0) {
        const QString suffix = text.mid(split + 1);
        bool alphabetic = !suffix.isEmpty();
        for (QChar c : suffix) {
            if (!c.isLetter()) {
                alphabetic = false;
                break;
            }
        }
        if (alphabetic) {
            time->setText(text.left(split).trimmed());
            ampm->setText(suffix);
            return;
        }
    }
    time->setText(text);
    ampm->clear();
}

void setClockDate(QGridLayout *layout, const QString &format) {
    while (QLayoutItem *item = layout->takeAt(0)) {
        if (QWidget *widget = item->widget())
            delete widget;
        delete item;
    }

    const QString text = formatLocalTime(format);
    const QStringList tokens = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    int column = 0;
    for (const QString &token : tokens) {
        bool numeric = !token.isEmpty();
        for (QChar c : token) {
            if (!c.isDigit() || c.unicode() > 0x7f) {
                numeric = false;
                break;
            }
        }
        auto *label = panelLabel(numeric ? "clock-daynum" : "clock-date", token);
        layout->addWidget(label, 0, column++, Qt::AlignCenter);
        // The labels are recreated every tick, so polish them now: the header
        // measures the date row immediately to pick its layout mode. Polish
        // after parenting so the bar's stylesheet is visible to the label.
        label->ensurePolished();
        // A widget added to an already-visible parent starts hidden, and a
        // hidden item is ignored by the layout: without this the date row
        // measures 0 px wide on the first tick and collapses.
        label->show();
    }
    if (column == 0) {
        auto *label = new QLabel;
        layout->addWidget(label, 0, 0);
        label->ensurePolished();
        label->show();
    }
}

ClockWidgets buildClockWidgets(const std::optional<HeaderButton> &leftButton,
                               const std::optional<HeaderButton> &rightButton,
                               const std::optional<HeaderButton> &dateLeftButton,
                               const std::optional<HeaderButton> &dateRightButton,
                               const LiveConfig &liveConfig,
                               std::function<HeaderArea::FontSizes()> fontSizes) {
    ClockWidgets clock;

    auto *area = new HeaderArea;

    auto *time = panelLabel("clock-time", QStringLiteral("--:--"));
    auto *ampm = panelLabel("clock-ampm");
    auto *timeWidget = new QWidget(area);
    auto *timeLayout = new QHBoxLayout(timeWidget);
    timeLayout->setContentsMargins(0, 0, 0, 0);
    timeLayout->setSpacing(3);
    timeLayout->addWidget(time);
    timeLayout->addWidget(ampm);

    auto *dateHost = new QWidget(area);
    auto *dateLayout = new QGridLayout(dateHost);
    dateLayout->setContentsMargins(0, 0, 0, 0);
    dateLayout->setSpacing(4);
    dateHost->setMinimumHeight(20);

    HeaderGlyphButton *left = leftButton ? headerButton(*leftButton, liveConfig) : nullptr;
    HeaderGlyphButton *right = rightButton ? headerButton(*rightButton, liveConfig) : nullptr;
    HeaderGlyphButton *dateLeft =
        dateLeftButton ? headerButton(*dateLeftButton, liveConfig) : nullptr;
    HeaderGlyphButton *dateRight =
        dateRightButton ? headerButton(*dateRightButton, liveConfig) : nullptr;

    area->setRows(timeWidget, dateHost, time, ampm, dateLayout);
    area->setButtons(left, right, dateLeft, dateRight);
    area->setFontSizes(std::move(fontSizes));

    clock.area = area;
    clock.time = time;
    clock.ampm = ampm;
    clock.dateLayout = dateLayout;
    return clock;
}

QLabel *hostKernelLabel(const QString &text, FontSize font, TextColor color) {
    auto *label = panelLabel("sub", text);
    label->setProperty("fs", fontSizeKey(font));
    label->setProperty("fc", textColorKey(color));
    label->setAlignment(Qt::AlignHCenter);
    return label;
}

std::optional<Panel> buildClock(const PanelConfig &config, const PanelContext &context, bool header) {
    QWidget *box = panelBox(context);

    const Config &global = context.config;
    std::vector<HeaderButton> buttons = global.header.empty()
                                            ? defaultHeaderButtons(global.actions)
                                            : global.header;
    std::optional<HeaderButton> timeLeft;
    std::optional<HeaderButton> timeRight;
    std::optional<HeaderButton> dateLeft;
    std::optional<HeaderButton> dateRight;
    if (header) {
        timeLeft = slotButton(buttons, HeaderSlot::TimeLeft);
        timeRight = slotButton(buttons, HeaderSlot::TimeRight);
        dateLeft = slotButton(buttons, HeaderSlot::DateLeft);
        dateRight = slotButton(buttons, HeaderSlot::DateRight);
    }

    const Theme &theme = context.theme;
    const LiveConfig live = context.currentConfig;
    auto fontSizes = [live, &global, &theme]() -> HeaderArea::FontSizes {
        const Config &cfg = live ? live() : global;
        return {cfg.font.small.value_or(theme.fontSmall),
                cfg.font.normal.value_or(theme.fontNormal),
                cfg.font.large.value_or(theme.fontLarge)};
    };

    ClockWidgets clock =
        buildClockWidgets(timeLeft, timeRight, dateLeft, dateRight, context.currentConfig,
                          std::move(fontSizes));

    QWidget *hostRow = nullptr;
    QWidget *kernelRow = nullptr;
    if (header && config.showHostname) {
        QString host = readProcFile("/proc/sys/kernel/hostname");
        if (config.shortHostname)
            host = host.section(QLatin1Char('.'), 0, 0);
        hostRow = hostKernelLabel(host, config.hostnameFont, config.hostnameColor);
    }
    if (header && config.showKernel) {
        const QString os = readProcFile("/proc/sys/kernel/ostype");
        const QString release = readProcFile("/proc/sys/kernel/osrelease");
        const QString shortRelease = release.section(QLatin1Char('-'), 0, 0);
        QString text;
        switch (config.kernelFormat) {
        case KernelFormat::OsFull: text = os + QLatin1Char(' ') + release; break;
        case KernelFormat::OsShort: text = os + QLatin1Char(' ') + shortRelease; break;
        case KernelFormat::OsOnly: text = os; break;
        case KernelFormat::Full: text = release; break;
        case KernelFormat::Short: text = shortRelease; break;
        }
        kernelRow = hostKernelLabel(text, config.kernelFont, config.kernelColor);
    }

    QVBoxLayout *layout = panelLayout(box);
    clock.area->setAuxRows(hostRow, kernelRow, config.hostAboveClock);
    if (config.showIcon.value_or(true)) {
        // Above the clock on a vertical bar. A horizontal bar's thickness has
        // no room to stack it, so there it sits beside the clock.
        if (context.horizontal)
            layout->setDirection(QBoxLayout::LeftToRight);
        layout->addWidget(headingIcon(context, box), 0,
                          context.horizontal ? Qt::AlignVCenter : Qt::AlignHCenter);
    }
    layout->addWidget(clock.area);

    const QString timeFormat =
        QString::fromStdString(config.timeFormat.value_or("%I:%M %p"));
    const QString dateFormat =
        QString::fromStdString(config.dateFormat.value_or("%a %d %b"));

    Panel panel;
    panel.widget = box;
    panel.interval = std::max(0.1, config.interval);
    panel.update = [time = clock.time, ampm = clock.ampm, dateLayout = clock.dateLayout,
                    area = clock.area, timeFormat, dateFormat] {
        setClockTime(time, ampm, timeFormat);
        setClockDate(dateLayout, dateFormat);
        // The date labels are new every tick; re-measure so the header can pick
        // the narrowest mode that still fits the current text.
        if (area)
            area->refresh();
    };
    return panel;
}

} // namespace

std::optional<Panel> buildHeaderPanel(const PanelConfig &config, const PanelContext &context) {
    if (config.kind == "header")
        return buildClock(config, context, true);
    if (config.kind == "clock")
        return buildClock(config, context, false);
    return std::nullopt;
}

} // namespace xerotop
