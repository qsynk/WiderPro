#include "app/shell/SelectionBar.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/SelectionOps.h"
#include "tools/SelectionSteps.h"
#include "tools/ToolManager.h"
#include "tools/select/EditTools.h"
#include "tools/select/SelectTool.h"
#include "widgets/kit/Kit.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QPainter>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr int kStep = 2; // Pixels one press of Grow or Shrink moves the edge
    const char *const kWanted = "interface/selectionBar";

    QVector<QPointer<SelectionBar>> &bars()
    {
        static QVector<QPointer<SelectionBar>> all;
        return all;
    }
}

bool SelectionBar::isWanted()
{
    return Preferences::instance()->value(QString::fromLatin1(kWanted), true).toBool();
}

void SelectionBar::setWanted(bool on)
{
    Preferences::instance()->setValue(QString::fromLatin1(kWanted), on);
    for (const QPointer<SelectionBar> &bar : std::as_const(bars()))
        if (bar)
            bar->refresh();
}

SelectionBar::SelectionBar(Document *doc, CanvasView *canvas, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_canvas(canvas)
    , m_row(new QHBoxLayout(this))
{
    setObjectName(QStringLiteral("selectionBar"));
    setAttribute(Qt::WA_NoMousePropagation);
    setCursor(Qt::ArrowCursor);
    m_row->setContentsMargins(kit::px(5), kit::px(3), kit::px(5), kit::px(3));
    m_row->setSpacing(kit::px(1));

    add(QStringLiteral("deselect"), QStringLiteral("actions/selection-clear-all"), tr("Deselect"));
    add(QStringLiteral("invert"), QStringLiteral("actions/selection-invert"), tr("Invert"));
    add(QStringLiteral("grow"), QStringLiteral("actions/selection-grow"),
        tr("Grow by %1 px").arg(kStep));
    add(QStringLiteral("shrink"), QStringLiteral("actions/selection-shrink"),
        tr("Shrink by %1 px").arg(kStep));
    add(QStringLiteral("fill"), QStringLiteral("tools/paint"), tr("Fill with the colour"));
    add(QStringLiteral("clear"), QStringLiteral("actions/delete"), tr("Clear what is inside"));
    add(QStringLiteral("copy"), QStringLiteral("actions/layer-add"), tr("Copy to a new layer"));
    add(QStringLiteral("move"), QStringLiteral("tools/transform"), tr("Move and transform"));

    connect(doc, &Document::selectionChanged, this, &SelectionBar::refresh);
    connect(doc, &Document::documentReset, this, &SelectionBar::refresh);
    connect(canvas, &CanvasView::viewChanged, this, &SelectionBar::refresh);
    canvas->installEventFilter(this);
    parent->installEventFilter(this);
    bars().removeAll(nullptr);
    bars() << this;
    hide();
}

void SelectionBar::add(const QString &step, const QString &icon, const QString &tip)
{
    auto *button = new kit::IconButton(icon, tip, this);
    button->setObjectName(step);
    button->setFocusPolicy(Qt::NoFocus);
    connect(button, &QToolButton::clicked, this, [this, step] { run(step); });
    m_row->addWidget(button);
}

void SelectionBar::refresh()
{
    const bool show = !m_penDown && isWanted() && m_doc->hasSelection();
    if (!show) {
        hide();
        return;
    }
    QRectF area = m_doc->selection().bounds();
    // An inverted selection has no edge of its own below: stay with the camera.
    if (m_doc->selection().outsideSelected || area.isEmpty())
        area = m_doc->scene().cameraRect();
    const QRectF view = m_canvas->stageToView().mapRect(area);
    adjustSize();
    const QPoint origin = m_canvas->mapTo(parentWidget(), QPoint(0, 0));
    const int gap = kit::px(12);
    int x = int(view.center().x()) - width() / 2;
    int y = int(view.bottom()) + gap;
    if (y + height() > m_canvas->height() - kit::px(44)) // Keep clear of the status pill
        y = int(view.top()) - gap - height();
    if (y < gap)
        y = m_canvas->height() - kit::px(44) - height();
    x = std::clamp(x, gap, std::max(gap, m_canvas->width() - width() - gap));
    move(origin + QPoint(x, y));
    QWidget::show();
    raise();
}

void SelectionBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(kit::track(), 1));
    p.setBrush(kit::card());
    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.drawRoundedRect(r, r.height() / 2, r.height() / 2);
}

bool SelectionBar::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_canvas) {
        switch (event->type()) {
        case QEvent::MouseButtonPress:
        case QEvent::TabletPress:
            m_penDown = true;
            hide();
            break;
        case QEvent::MouseButtonRelease:
        case QEvent::TabletRelease:
            m_penDown = false;
            // After the tool has had the release and changed the selection.
            QTimer::singleShot(0, this, &SelectionBar::refresh);
            break;
        case QEvent::Resize:
            QTimer::singleShot(0, this, &SelectionBar::refresh);
            break;
        default:
            break;
        }
    } else if (event->type() == QEvent::Resize) {
        QTimer::singleShot(0, this, &SelectionBar::refresh);
    }
    return false;
}

bool SelectionBar::run(const QString &step)
{
    if (!m_doc->hasSelection())
        return false;
    if (step == QLatin1String("deselect")) {
        m_doc->clearSelection();
        return true;
    }
    if (step == QLatin1String("invert"))
        return selops::invertSelection(*m_doc);
    if (step == QLatin1String("grow"))
        return selops::growSelection(*m_doc, kStep);
    if (step == QLatin1String("shrink"))
        return selops::shrinkSelection(*m_doc, kStep);
    ToolManager *tools = m_canvas->toolManager();
    QString why;
    bool done = false;
    if (step == QLatin1String("fill"))
        done = selsteps::fill(*m_doc, &why);
    else if (step == QLatin1String("clear"))
        done = selsteps::clear(*m_doc,
            tools ? qobject_cast<CutterTool *>(tools->tool(QStringLiteral("cutter"))) : nullptr, &why);
    else if (step == QLatin1String("copy"))
        done = selsteps::copyToLayer(*m_doc, &why);
    if (!why.isEmpty() && tools)
        emit tools->message(why, 3000);
    if (done)
        return true;
    if (step == QLatin1String("move"))
        return moveSelected();
    return false;
}

bool SelectionBar::moveSelected()
{
    ToolManager *tools = m_canvas->toolManager();
    auto *select = tools ? qobject_cast<SelectTool *>(tools->tool(QStringLiteral("select"))) : nullptr;
    if (!select)
        return false;
    // The area becomes what the Select tool holds; left in place it would clip
    // the pixels where they are dropped.
    const QPainterPath outline = m_doc->selection().outline();
    m_doc->clearSelection();
    tools->setCurrentTool(select);
    select->selectInArea(outline);
    return true;
}

} // namespace wp

WP_REGISTER_COMMAND({ "view.selectionBar", QT_TRANSLATE_NOOP("wp::Commands", "Selection Bar"),
    "View", 342, {},
    [](const wp::AppContext &) { wp::SelectionBar::setWanted(!wp::SelectionBar::isWanted()); }, {},
    [](const wp::AppContext &) { return wp::SelectionBar::isWanted(); } })
