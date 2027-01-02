#include "app/tabs/TabStrip.h"

#include "app/Theme.h"
#include "app/tabs/ProjectTabs.h"
#include "panels/layers/LayerTreeModel.h"
#include "widgets/kit/Kit.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFileInfo>
#include <QHelpEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QToolTip>
#include <QUrl>

#include <algorithm>
#include <utility>

namespace wp {
namespace {

    constexpr int kWide = 170, kNarrow = 76; // At scale 1

    QString layerMime()
    {
        return QString::fromLatin1(LayerTreeModel::kMimeType);
    }

} // namespace

TabStrip::TabStrip(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("projectTabs"));
    setMouseTracking(true);
    setAcceptDrops(true);
    setFocusPolicy(Qt::NoFocus);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_overTimer.setSingleShot(true);
    m_overTimer.setInterval(500);
    connect(&m_overTimer, &QTimer::timeout, this, [this] {
        // Not for layers: they are dropped on the tab itself.
        if (m_tabs && m_over >= 0)
            m_tabs->activate(m_over);
    });
    connect(kit::KitNotifier::instance(), &kit::KitNotifier::metricsChanged, this, [this] {
        updateGeometry();
        update();
    });
}

void TabStrip::setTabs(ProjectTabs *tabs)
{
    m_tabs = tabs;
    connect(tabs, &ProjectTabs::changed, this, [this] {
        updateGeometry();
        update();
    });
}

QSize TabStrip::sizeHint() const
{
    return { kit::px(kWide) * (m_tabs ? m_tabs->count() : 1) + kit::px(30), kit::px(26) };
}

QSize TabStrip::minimumSizeHint() const
{
    return { kit::px(kNarrow + 30), kit::px(26) };
}

int TabStrip::tabWidth() const
{
    const int n = std::max(1, m_tabs ? m_tabs->count() : 1);
    return std::clamp((width() - kit::px(30)) / n, kit::px(kNarrow), kit::px(kWide));
}

// With more projects than fit, those around the one in front are shown.
int TabStrip::firstShown() const
{
    if (!m_tabs)
        return 0;
    const int fit = std::max(1, (width() - kit::px(30)) / tabWidth());
    if (m_tabs->count() <= fit)
        return 0;
    return std::clamp(m_tabs->current() - fit / 2, 0, m_tabs->count() - fit);
}

QRect TabStrip::tabRect(int index) const
{
    const int w = tabWidth();
    const int fit = std::max(1, (width() - kit::px(30)) / w);
    const int place = index - firstShown();
    if (!m_tabs || index >= m_tabs->count() || place < 0 || place >= fit)
        return {};
    return { place * w, 0, w - kit::px(2), height() };
}

QRect TabStrip::closeRect(int index) const
{
    const QRect r = tabRect(index);
    const int s = kit::px(16);
    return r.isEmpty() ? QRect() : QRect(r.right() - s - kit::px(4), r.center().y() - s / 2 + 1, s, s);
}

int TabStrip::plusLeft() const
{
    const int fit = std::max(1, (width() - kit::px(30)) / tabWidth());
    return std::min(fit, m_tabs ? m_tabs->count() : 0) * tabWidth();
}

QRect TabStrip::plusRect() const
{
    const int s = kit::px(24);
    return { plusLeft() + kit::px(2), (height() - s) / 2, s, s };
}

int TabStrip::tabAt(const QPoint &pos) const
{
    for (int i = 0; m_tabs && i < m_tabs->count(); ++i)
        if (tabRect(i).contains(pos))
            return i;
    return -1;
}

void TabStrip::paintEvent(QPaintEvent *)
{
    if (!m_tabs)
        return;
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const ThemeColors &c = Theme::colors();
    const double radius = kit::px(6);
    const auto tab = [&](int i, QRect r) {
        const bool front = i == m_tabs->current(), hovered = i == m_hover || i == m_over;
        if (front || hovered) {
            p.setPen(Qt::NoPen);
            p.setBrush(front ? c.panel : kit::hover());
            p.drawRoundedRect(r, radius, radius);
        } else if (i + 1 < m_tabs->count() && i + 1 != m_tabs->current() && i + 1 != m_hover) {
            p.setPen(c.border);
            p.drawLine(r.right() + 1, r.top() + kit::px(7), r.right() + 1, r.bottom() - kit::px(7));
        }
        const bool close = (hovered || front) && m_over < 0;
        const QRect x = closeRect(i).translated(r.topLeft() - tabRect(i).topLeft());
        QRect text = r.adjusted(kit::px(10), 0, -kit::px(8), 0);
        text.setRight(x.left() - kit::px(4));
        kit::drawLabel(p, text, m_tabs->name(i), front ? c.text : c.textDim);
        if (close && i == m_hover) {
            if (m_hoverClose) {
                p.setPen(Qt::NoPen);
                p.setBrush(c.border);
                p.drawRoundedRect(x, kit::px(4), kit::px(4));
            }
            icon(QStringLiteral("actions/close")).paint(&p, x.adjusted(kit::px(2), kit::px(2), -kit::px(2), -kit::px(2)));
        } else if (m_tabs->isModified(i)) {
            // Where the cross is when the pointer comes: not saved yet.
            p.setPen(Qt::NoPen);
            p.setBrush(front ? c.accent : c.textDim);
            const double d = kit::px(6);
            p.drawEllipse(QRectF(x.center().x() - d / 2 + 0.5, x.center().y() - d / 2 + 0.5, d, d));
        }
    };
    for (int i = 0; i < m_tabs->count(); ++i)
        if (const QRect r = tabRect(i); !r.isEmpty() && !(m_dragging && i == m_pressed))
            tab(i, r);
    if (m_dragging)
        tab(m_pressed, tabRect(m_pressed).translated(m_dragX, 0));
    const QRect plus = plusRect();
    if (m_hover == m_tabs->count()) {
        p.setPen(Qt::NoPen);
        p.setBrush(kit::hover());
        p.drawRoundedRect(plus, radius, radius);
    }
    icon(QStringLiteral("actions/add")).paint(&p, plus.adjusted(kit::px(5), kit::px(5), -kit::px(5), -kit::px(5)));
}

void TabStrip::hover(const QPoint &pos)
{
    const int at = tabAt(pos);
    const int now = at >= 0 ? at : plusRect().contains(pos) && m_tabs ? m_tabs->count() : -1;
    const bool close = at >= 0 && closeRect(at).contains(pos);
    if (now == m_hover && close == m_hoverClose)
        return;
    m_hover = now;
    m_hoverClose = close;
    update();
}

void TabStrip::mousePressEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    hover(pos);
    const int at = tabAt(pos);
    m_pressed = at;
    m_pressPos = pos;
    m_dragging = false;
    m_dragX = 0;
    m_pressedClose = at >= 0
        && (event->button() == Qt::MiddleButton
            || (event->button() == Qt::LeftButton && closeRect(at).contains(pos)));
    // At once, not on release: it feels quicker.
    if (event->button() == Qt::LeftButton && at >= 0 && !m_pressedClose)
        m_tabs->activate(at);
}

void TabStrip::mouseMoveEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    if (!(event->buttons() & Qt::LeftButton) || m_pressed < 0 || m_pressedClose) {
        hover(pos);
        return;
    }
    if (!m_dragging && (pos - m_pressPos).manhattanLength() < QApplication::startDragDistance())
        return;
    m_dragging = true;
    const int w = tabWidth();
    const QRect mine = tabRect(m_pressed);
    m_dragX = std::clamp(pos.x() - m_pressPos.x(), -mine.left(), std::max(0, plusLeft() - w - mine.left()));
    const int from = m_pressed;
    const int to = std::clamp(from + (m_dragX > w / 2 ? 1 : m_dragX < -w / 2 ? -1 : 0), 0, m_tabs->count() - 1);
    if (to != from) {
        m_pressPos.rx() += (to - from) * w;
        m_dragX -= (to - from) * w;
        m_pressed = to;
        m_tabs->move(from, to);
    }
    update();
}

void TabStrip::mouseReleaseEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const int pressed = std::exchange(m_pressed, -1);
    const bool dragged = std::exchange(m_dragging, false);
    update();
    if (dragged)
        return;
    if (pressed < 0) {
        if (event->button() == Qt::LeftButton && plusRect().contains(m_pressPos) && plusRect().contains(pos))
            emit newRequested();
        return;
    }
    if (m_pressedClose && tabAt(pos) == pressed
        && (event->button() == Qt::MiddleButton || closeRect(pressed).contains(pos)))
        m_tabs->close(pressed);
}

void TabStrip::leaveEvent(QEvent *)
{
    m_hover = -1;
    m_hoverClose = false;
    update();
}

void TabStrip::wheelEvent(QWheelEvent *event)
{
    const int d = event->angleDelta().y() ? event->angleDelta().y() : event->angleDelta().x();
    if (m_tabs && std::abs(d) >= 60)
        m_tabs->step(d > 0 ? -1 : 1);
    event->accept();
}

void TabStrip::showAll()
{
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    for (int i = 0; i < m_tabs->count(); ++i) {
        QAction *a = menu->addAction(m_tabs->name(i) + (m_tabs->isModified(i) ? QStringLiteral("  \u2022") : QString()),
            this, [this, i] { m_tabs->activate(i); });
        a->setCheckable(true);
        a->setChecked(i == m_tabs->current());
    }
    menu->popup(mapToGlobal(plusRect().bottomLeft()));
}

void TabStrip::contextMenuEvent(QContextMenuEvent *event)
{
    if (!m_tabs)
        return;
    const int at = tabAt(event->pos());
    if (at < 0)
        return showAll();
    auto *menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(tr("Close"), this, [this, at] { m_tabs->close(at); });
    menu->addAction(tr("Close Others"), this, [this, at] { m_tabs->closeOthers(at); })
        ->setEnabled(m_tabs->count() > 1);
    menu->addSeparator();
    menu->addAction(tr("Project Information..."), this, [this, at] {
        if (m_tabs->activate(at))
            emit infoRequested();
    });
    const QString path = m_tabs->path(at);
    menu->addAction(tr("Show in Folder"), this, [path] {
        QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
    })->setEnabled(!path.isEmpty());
    menu->popup(event->globalPos());
}

void TabStrip::dragEnterEvent(QDragEnterEvent *event)
{
    if (m_tabs && (event->mimeData()->hasFormat(layerMime()) || event->mimeData()->hasUrls()))
        event->acceptProposedAction();
}

void TabStrip::dragMoveEvent(QDragMoveEvent *event)
{
    const int at = tabAt(event->position().toPoint());
    const bool layers = event->mimeData()->hasFormat(layerMime());
    if (at != m_over) {
        m_over = at;
        update();
        if (layers || at < 0 || at == m_tabs->current())
            m_overTimer.stop();
        else
            m_overTimer.start(); // Files go on to the canvas of that project
    }
    if (layers && at >= 0 && at != m_tabs->current()) {
        event->setDropAction(Qt::CopyAction);
        event->accept();
    } else {
        event->ignore();
    }
}

void TabStrip::dragLeaveEvent(QDragLeaveEvent *)
{
    m_over = -1;
    m_overTimer.stop();
    update();
}

void TabStrip::dropEvent(QDropEvent *event)
{
    const int at = std::exchange(m_over, -1);
    m_overTimer.stop();
    update();
    if (at < 0 || !event->mimeData()->hasFormat(layerMime()))
        return;
    event->setDropAction(Qt::CopyAction); // They stay where they are as well
    event->accept();
    emit layersDropped(at, event->mimeData()->data(layerMime()));
}

bool TabStrip::event(QEvent *event)
{
    if (event->type() == QEvent::ToolTip && m_tabs) {
        auto *help = static_cast<QHelpEvent *>(event);
        QString text;
        if (const int at = tabAt(help->pos()); at >= 0) {
            const QString path = m_tabs->path(at);
            text = (path.isEmpty() ? m_tabs->name(at) : QDir::toNativeSeparators(path)) + QLatin1Char('\n')
                + (m_tabs->isModified(at) ? tr("Not saved yet")
                       : m_tabs->at(at)->asleep.isEmpty() ? tr("Saved")
                                                          : tr("Opens when you go there"));
        } else if (plusRect().contains(help->pos())) {
            text = tr("Open or make another project. It gets a tab of its own.");
        }
        if (text.isEmpty())
            QToolTip::hideText();
        else
            QToolTip::showText(help->globalPos(), text, this);
        return true;
    }
    return QWidget::event(event);
}

} // namespace wp
