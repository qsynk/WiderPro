#include "tools/space/SpaceBar.h"

#include "app/ActionManager.h"
#include "app/MainWindow.h"
#include "canvas/CanvasView.h"
#include "tools/space/SpaceTool.h"
#include "widgets/kit/Kit.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QMenu>
#include <QPainter>

namespace wp::space {

SpaceBar::SpaceBar(SpaceTool &tool)
    : m_tool(tool)
{
    m_row = new QHBoxLayout(this);
    m_row->setContentsMargins(kit::px(6), kit::px(4), kit::px(6), kit::px(4));
    m_row->setSpacing(kit::px(2));
    const char *const icons[5] = { "space/pose", "space/move", "space/turn", "space/size", "space/shape" };
    const QString tips[5] = { tr("Pose\nDrag hands, feet and other joints"), tr("Move\nHandles to move an object"),
        tr("Turn\nRings to turn an object"), tr("Size\nHandles to resize an object"),
        tr("Shape\nPoints, edges and faces of an object") };
    for (int i = 0; i < 5; ++i) {
        m_modes[i] = button(QLatin1String(icons[i]), tips[i]);
        m_modes[i]->setCheckable(true);
        connect(m_modes[i], &QToolButton::clicked, this, [this, i] {
            m_tool.setMode(SpaceTool::Mode(i));
            sync();
        });
    }
    // Shown while shaping: what a click takes hold of.
    m_parts = new QWidget(this);
    auto *parts = new QHBoxLayout(m_parts);
    parts->setContentsMargins(kit::px(10), 0, 0, 0);
    parts->setSpacing(kit::px(2));
    const char *const elementIcons[3] = { "space/points", "space/edges", "space/faces" };
    const QString elementTips[3] = { tr("Points"), tr("Edges"), tr("Faces") };
    for (int i = 0; i < 3; ++i) {
        m_elements[i] = new kit::IconButton(QLatin1String(elementIcons[i]), elementTips[i], m_parts);
        m_elements[i]->setCheckable(true);
        m_elements[i]->setFocusPolicy(Qt::NoFocus);
        parts->addWidget(m_elements[i]);
        connect(m_elements[i], &QToolButton::clicked, this, [this, i] {
            m_tool.setElement(SpaceTool::Element(i));
            sync();
        });
    }
    m_box = new kit::IconButton(QStringLiteral("space/box"), tr("Box\nDragging chooses everything in a box"), m_parts);
    m_box->setCheckable(true);
    m_box->setFocusPolicy(Qt::NoFocus);
    parts->addWidget(m_box);
    connect(m_box, &QToolButton::clicked, this, [this](bool on) { m_tool.setBoxSelects(on); });
    m_row->addWidget(m_parts);
    m_row->addSpacing(kit::px(12));
    m_free = button(QStringLiteral("space/view"),
        tr("Look around freely\nThe picture of the page stays as it is"));
    m_free->setCheckable(true);
    connect(m_free, &QToolButton::clicked, this, [this](bool on) { m_tool.setFreeView(on); });
    connect(button(QStringLiteral("space/frame"), tr("Show all (F)\nBrings the chosen object into the picture")),
        &QToolButton::clicked, this, [this] { m_tool.frameChosen(); });
    m_grid = button(QStringLiteral("space/grid"), tr("Floor grid\nOnly on screen, never in the picture"));
    m_grid->setCheckable(true);
    connect(m_grid, &QToolButton::clicked, this, [this](bool on) { m_tool.setGrid(on); });
    m_row->addSpacing(kit::px(12));
    auto *add = button(QStringLiteral("space/add"), tr("Add\nA mannequin, a shape, letters or a model file"));
    connect(add, &QToolButton::clicked, this, [add] {
        QMenu menu(add);
        for (const char *id : { "insert.3d.mannequin", "insert.3d.hand", "", "insert.3d.cube", "insert.3d.sphere",
                 "insert.3d.cylinder", "insert.3d.cone", "insert.3d.plane", "insert.3d.torus", "insert.3d.capsule",
                 "insert.3d.stairs", "insert.3d.arch", "", "insert.3d.text", "insert.3d.file" }) {
            if (!*id)
                menu.addSeparator();
            else if (QAction *a = ActionManager::instance()->action(QLatin1String(id)))
                menu.addAction(a);
        }
        menu.exec(add->mapToGlobal(QPoint(0, add->height())));
    });
    connect(button(QStringLiteral("space/draw"), tr("Turn into drawing\nLines, colours and shade on layers you can edit")),
        &QToolButton::clicked, this, [] {
            if (QAction *a = ActionManager::instance()->action(QStringLiteral("insert.3d.draw")))
                a->trigger();
        });
    auto *panel = button(QStringLiteral("space/panel"), tr("3D panel\nPoses, objects, modelling and looks"));
    connect(panel, &QToolButton::clicked, this, [this] {
        if (auto *window = m_canvas ? qobject_cast<MainWindow *>(m_canvas->window()) : nullptr)
            window->showPanel(QStringLiteral("space3d"));
    });
    connect(&m_tool, &Tool::optionsChanged, this, &SpaceBar::sync);
    sync();
}

kit::IconButton *SpaceBar::button(const QString &icon, const QString &tip)
{
    auto *b = new kit::IconButton(icon, tip, this);
    b->setFocusPolicy(Qt::NoFocus);
    m_row->addWidget(b);
    return b;
}

void SpaceBar::sync()
{
    for (int i = 0; i < 5; ++i)
        m_modes[i]->setChecked(int(m_tool.mode()) == i);
    for (int i = 0; i < 3; ++i)
        m_elements[i]->setChecked(int(m_tool.element()) == i);
    m_box->setChecked(m_tool.boxSelects());
    m_parts->setVisible(m_tool.mode() == SpaceTool::Mode::Shape);
    m_row->activate();
    place();
    m_grid->setChecked(m_tool.grid());
    m_free->setChecked(m_tool.isFreeView());
}

void SpaceBar::attach(CanvasView *canvas)
{
    // Beside the canvas, not in it: with a graphics card the canvas itself is
    // not what is on screen.
    m_canvas = canvas;
    QWidget *host = canvas;
    for (QWidget *w = canvas; w; w = w->parentWidget())
        if (qstrcmp(w->metaObject()->className(), "wp::CanvasFrame") == 0)
            host = w;
    setParent(host);
    host->installEventFilter(this);
    canvas->installEventFilter(this);
    show();
    place();
    raise();
}

void SpaceBar::place()
{
    if (!m_canvas || !parentWidget())
        return;
    adjustSize();
    const QPoint top = m_canvas->mapTo(parentWidget(), QPoint(0, 0));
    move(top.x() + std::max(0, (m_canvas->width() - width()) / 2), top.y() + kit::px(8));
}

bool SpaceBar::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize || event->type() == QEvent::Move)
        place();
    return QWidget::eventFilter(watched, event);
}

void SpaceBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(kit::card());
    p.drawRoundedRect(QRectF(rect()), kit::px(10), kit::px(10));
}

} // namespace wp::space
