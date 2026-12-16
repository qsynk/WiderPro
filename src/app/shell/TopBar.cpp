#include "app/shell/TopBar.h"

#include "app/Theme.h"
#include "app/shell/BarWidgets.h"

#include <QFontMetrics>
#include <QMenuBar>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QToolButton>

#include <algorithm>

namespace wp {

namespace {
    constexpr int kBarHeight = 40;
    constexpr int kControl = 26;
    constexpr int kSegmentPad = 14;
} // namespace

// ---------------------------------------------------------------------------
// PageTabs

PageTabs::PageTabs(QWidget *parent)
    : QWidget(parent)
{
    setMouseTracking(true);
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(kControl);
    setFocusPolicy(Qt::NoFocus);
}

void PageTabs::setTabs(const QVector<Tab> &tabs)
{
    m_tabs = tabs;
    if (m_current.isEmpty() && !tabs.isEmpty())
        m_current = tabs.first().id;
    updateGeometry();
    update();
}

void PageTabs::setCurrent(const QString &id)
{
    if (m_current == id)
        return;
    m_current = id;
    update();
}

int PageTabs::segmentWidth(int index) const
{
    const QFontMetrics fm(font());
    return fm.horizontalAdvance(m_tabs.at(index).title) + kSegmentPad * 2;
}

QRect PageTabs::segmentRect(int index) const
{
    int x = 2;
    for (int i = 0; i < index; ++i)
        x += segmentWidth(i);
    return QRect(x, 2, segmentWidth(index), height() - 4);
}

QSize PageTabs::sizeHint() const
{
    int w = 4;
    for (int i = 0; i < m_tabs.size(); ++i)
        w += segmentWidth(i);
    return QSize(w, kControl);
}

int PageTabs::indexAt(const QPoint &pos) const
{
    for (int i = 0; i < m_tabs.size(); ++i)
        if (segmentRect(i).contains(pos))
            return i;
    return -1;
}

void PageTabs::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    p.setPen(Qt::NoPen);
    p.setBrush(c.base);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
    p.setPen(c.border);
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);

    for (int i = 0; i < m_tabs.size(); ++i) {
        const QRect r = segmentRect(i);
        const bool current = m_tabs.at(i).id == m_current;
        if (current) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.accent);
            p.drawRoundedRect(r, 5, 5);
        } else if (i == m_hover) {
            p.setPen(Qt::NoPen);
            p.setBrush(c.panelAlt);
            p.drawRoundedRect(r, 5, 5);
        }
        p.setPen(current ? c.accentText : (i == m_hover ? c.text : c.textDim));
        QFont f = font();
        f.setWeight(current ? QFont::DemiBold : QFont::Medium);
        p.setFont(f);
        p.drawText(r, Qt::AlignCenter, m_tabs.at(i).title);
    }
}

void PageTabs::mouseMoveEvent(QMouseEvent *event)
{
    const int i = indexAt(event->position().toPoint());
    if (i != m_hover) {
        m_hover = i;
        update();
    }
}

void PageTabs::leaveEvent(QEvent *)
{
    m_hover = -1;
    update();
}

void PageTabs::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton)
        return;
    const int i = indexAt(event->position().toPoint());
    if (i >= 0)
        emit activated(m_tabs.at(i).id);
}

// ---------------------------------------------------------------------------
// TopBar

TopBar::TopBar(QWidget *parent)
    : QWidget(parent)
    , m_menuBar(new QMenuBar(this))
    , m_tabs(new PageTabs(this))
    , m_cutChip(new QToolButton(this))
    , m_undo(makeBarButton(QStringLiteral("actions/undo"), tr("Undo"), false, this))
    , m_redo(makeBarButton(QStringLiteral("actions/redo"), tr("Redo"), false, this))
    , m_palette(new QPushButton(this))
    , m_settings(makeBarButton(QStringLiteral("actions/settings"), tr("Preferences"), false, this))
{
    setObjectName(QStringLiteral("topBar"));
    setFixedHeight(kBarHeight);
    m_menuBar->setObjectName(QStringLiteral("topMenuBar"));
    m_menuBar->setNativeMenuBar(false);

    m_cutChip->setObjectName(QStringLiteral("cutChip"));
    m_cutChip->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_cutChip->setFixedHeight(kControl);
    m_cutChip->setToolTip(tr("Cut Information"));
    m_cutChip->setFocusPolicy(Qt::NoFocus);

    m_palette->setObjectName(QStringLiteral("paletteButton"));
    m_palette->setIcon(icon(QStringLiteral("actions/search")));
    m_palette->setIconSize(QSize(16, 16));
    m_palette->setFixedHeight(kControl);
    m_palette->setFocusPolicy(Qt::NoFocus);
    m_palette->setToolTip(tr("Command palette"));
    m_palette->setText(tr("Commands"));
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this,
        [this]() { m_palette->setIcon(icon(QStringLiteral("actions/search"))); });

    m_undo->setEnabled(false);
    m_redo->setEnabled(false);

    connect(m_tabs, &PageTabs::activated, this, &TopBar::pageRequested);
    connect(m_cutChip, &QToolButton::clicked, this, &TopBar::cutInfoRequested);
    connect(m_undo, &QToolButton::clicked, this, &TopBar::undoRequested);
    connect(m_redo, &QToolButton::clicked, this, &TopBar::redoRequested);
    connect(m_palette, &QPushButton::clicked, this, &TopBar::paletteRequested);
    connect(m_settings, &QToolButton::clicked, this, &TopBar::settingsRequested);
}

void TopBar::setPages(const QVector<PageDef> &pages)
{
    QVector<PageTabs::Tab> tabs;
    for (const PageDef &p : pages)
        tabs.push_back({ p.id, p.title });
    m_tabs->setTabs(tabs);
    layoutChildren();
}

void TopBar::setCutText(const QString &sceneName, const QString &cutChip)
{
    m_cutText = cutChip.isEmpty() ? sceneName : sceneName + QStringLiteral("  ·  ") + cutChip;
    if (m_cutText.isEmpty())
        m_cutText = tr("Cut information");
    m_cutChip->setToolTip(tr("Cut Information\n%1").arg(m_cutText));
    layoutChildren();
}

void TopBar::setUndoState(
    bool canUndo, const QString &undoText, bool canRedo, const QString &redoText)
{
    m_undo->setEnabled(canUndo);
    m_redo->setEnabled(canRedo);
    m_undo->setToolTip(canUndo ? tr("Undo %1").arg(undoText) : tr("Undo"));
    m_redo->setToolTip(canRedo ? tr("Redo %1").arg(redoText) : tr("Redo"));
}

void TopBar::setPaletteHint(const QString &shortcutText)
{
    m_palette->setText(shortcutText.isEmpty()
            ? tr("Commands")
            : tr("Commands   %1").arg(shortcutText));
    layoutChildren();
}

void TopBar::layoutChildren()
{
    const int h = height();

    // Right cluster, laid out right to left.
    int right = width() - 10;
    m_settings->setGeometry(right - kControl, (h - kControl) / 2, kControl, kControl);
    right -= kControl + 8;
    const QFontMetrics pm(m_palette->font());
    const int paletteW = std::max(120, pm.horizontalAdvance(m_palette->text()) + 16 + 12 + 14);
    m_palette->setGeometry(right - paletteW, (h - kControl) / 2, paletteW, kControl);
    right -= paletteW + 12;
    m_redo->move(right - kControl, (h - kControl) / 2);
    right -= kControl;
    m_undo->move(right - kControl, (h - kControl) / 2);
    right -= kControl + 8;

    const QFontMetrics fm(m_cutChip->font());
    const int tabsW = m_tabs->sizeHint().width();
    const int menuHint = m_menuBar->sizeHint().width();
    const int chipMax = 240;
    int chipW = std::min(chipMax, fm.horizontalAdvance(m_cutText) + 36);
    // Everything must fit; drop the cut chip first, then squeeze the menus,
    // and finally clip the page tabs rather than let widgets overlap.
    const int menuMin = std::min(menuHint, 120);
    if (6 + menuMin + 12 + tabsW + 12 + chipW + 12 > right)
        chipW = 0;
    m_cutChip->setVisible(chipW > 0);
    int rightEdge = right;
    if (chipW > 0) {
        m_cutChip->setText(fm.elidedText(m_cutText, Qt::ElideRight, chipW - 36));
        m_cutChip->setFixedWidth(chipW);
        m_cutChip->move(right - chipW, (h - kControl) / 2);
        rightEdge = right - chipW - 12;
    }

    // Menus on the left.
    const int menuH = m_menuBar->sizeHint().height();
    const int menuRoom = std::max(40, rightEdge - tabsW - 12 - 6 - 12);
    const int menuW = std::min(menuHint, std::max(40, std::min(menuRoom, rightEdge / 2)));
    m_menuBar->setGeometry(6, (h - menuH) / 2, menuW, menuH);
    const int leftEdge = 6 + menuW + 12;

    // Page tabs centred in the window, nudged only when they would collide.
    const int availW = std::max(0, rightEdge - leftEdge);
    const int w = std::min(tabsW, availW);
    int x = (width() - w) / 2;
    x = std::min(x, rightEdge - w);
    x = std::max(x, leftEdge);
    m_tabs->setGeometry(x, (h - kControl) / 2, w, kControl);
}

void TopBar::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    layoutChildren();
}

void TopBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const ThemeColors &c = Theme::colors();
    p.fillRect(rect(), c.window);
    p.setPen(c.border);
    p.drawLine(0, height() - 1, width(), height() - 1);
}

} // namespace wp
