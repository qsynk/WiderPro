#include "tools/camera/CameraSwitches.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "panels/timeline/TimelinePanel.h"
#include "widgets/kit/Kit.h"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace wp {

namespace cameras {

int add(Document &doc, int frame)
{
    const Scene &s = doc.scene();
    if (s.rig.cameraCount() >= 26)
        return 0;
    const int number = s.rig.cameraCount();
    const QTransform now = camera::pose(s, s.rig.cameraAt(frame), frame, false);
    const LayerTransform &was = s.rig.cameraAt(frame) > 0
        ? s.rig.others[s.rig.cameraAt(frame) - 1].move
        : s.camera;
    CameraSetup next;
    next.move.channel(Channel::PosX).setBaseValue(now.map(QPointF()).x());
    next.move.channel(Channel::PosY).setBaseValue(now.map(QPointF()).y());
    for (const Channel c : { Channel::ScaleX, Channel::ScaleY, Channel::Rotation })
        next.move.channel(c).setBaseValue(was.channel(c).valueAt(frame));
    doc.modifyCameraState(
        QCoreApplication::translate("wp::CameraSwitchTrack", "Add Camera"), [&](CameraState &state) {
            state.rig.others.push_back(next);
            state.rig.cuts.insert(frame, number);
        });
    return number;
}

void switchTo(Document &doc, int frame, int camera)
{
    const CameraRig &rig = doc.scene().rig;
    if (camera < 0 || camera >= rig.cameraCount() || rig.cameraAt(frame) == camera)
        return;
    doc.modifyCameraState(QCoreApplication::translate("wp::CameraSwitchTrack", "Switch Camera"),
        [&](CameraState &state) { state.rig.cuts.insert(frame, camera); });
}

void removeSwitch(Document &doc, int frame)
{
    if (!doc.scene().rig.cuts.contains(frame))
        return;
    doc.modifyCameraState(
        QCoreApplication::translate("wp::CameraSwitchTrack", "Remove Camera Switch"),
        [&](CameraState &state) { state.rig.cuts.remove(frame); });
}

void remove(Document &doc, int camera)
{
    if (camera < 1 || camera >= doc.scene().rig.cameraCount())
        return;
    doc.modifyCameraState(
        QCoreApplication::translate("wp::CameraSwitchTrack", "Delete Camera"),
        [&](CameraState &state) {
            state.rig.others.removeAt(camera - 1);
            for (int &n : state.rig.cuts)
                n = n == camera ? 0 : n > camera ? n - 1 : n;
        });
}

} // namespace cameras

CameraSwitchTrack::CameraSwitchTrack(Document *doc, TimelineView *view, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
    , m_view(view)
{
    setObjectName(QStringLiteral("cameraSwitches"));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    setMouseTracking(true);
    setToolTip(tr("Which camera is on. Drag a switch to move it; right click for more."));
    view->installEventFilter(this); // Scrolls and zooms with the frames
    connect(doc, &Document::cameraChanged, this, &CameraSwitchTrack::sync);
    connect(doc, &Document::documentReset, this, &CameraSwitchTrack::sync);
    sync();
}

void CameraSwitchTrack::sync()
{
    setVisible(m_doc && m_doc->scene().rig.cameraCount() > 1);
    update();
}

bool CameraSwitchTrack::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_view && event->type() == QEvent::Paint)
        update();
    return QWidget::eventFilter(watched, event);
}

QSize CameraSwitchTrack::sizeHint() const
{
    return { 200, kit::px(22) };
}

int CameraSwitchTrack::xOfFrame(int frame) const
{
    return m_view->cellRect(0, frame).x();
}

int CameraSwitchTrack::frameAt(int x) const
{
    const int width = std::max(1, m_view->frameWidth());
    const int from = x - xOfFrame(0);
    return std::clamp(from / width, 0, std::max(0, m_doc->scene().frameCount - 1));
}

int CameraSwitchTrack::switchNear(int x) const
{
    const auto &cuts = m_doc->scene().rig.cuts;
    for (auto it = cuts.cbegin(); it != cuts.cend(); ++it)
        if (std::abs(x - xOfFrame(it.key())) <= kit::px(5))
            return it.key();
    return -1;
}

void CameraSwitchTrack::paintEvent(QPaintEvent *)
{
    if (!m_doc || !m_view)
        return;
    const Scene &s = m_doc->scene();
    QPainter p(this);
    const QRect grid = m_view->gridViewport();
    p.setPen(palette().color(QPalette::Text));
    p.drawText(QRect(kit::px(10), 0, grid.left() - kit::px(10), height()), Qt::AlignVCenter,
        tr("Cameras"));
    p.setClipRect(QRect(grid.left(), 0, grid.width(), height()));
    static const QColor colours[]
        = { { 70, 130, 210 }, { 205, 120, 50 }, { 90, 160, 90 }, { 160, 90, 190 } };
    int from = 0;
    while (from < s.frameCount) {
        const auto next = s.rig.cuts.upperBound(from);
        const int to = next == s.rig.cuts.cend() ? s.frameCount : std::min(next.key(), s.frameCount);
        const int camera = s.rig.cameraAt(from);
        const QRect block(xOfFrame(from), 2, xOfFrame(to) - xOfFrame(from) - 1, height() - 4);
        p.setPen(Qt::NoPen);
        p.setBrush(colours[camera % 4]);
        p.drawRoundedRect(block, 4, 4);
        p.setPen(Qt::white);
        // The name stays in view while its stretch is scrolled past.
        const QRect seen = block.intersected(QRect(grid.left(), 0, grid.width(), height()));
        p.drawText(seen.adjusted(kit::px(6), 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft,
            camera::name(camera));
        from = to;
    }
    p.setPen(QPen(Theme::colors().accent, 2));
    const int now = xOfFrame(m_doc->currentFrame()) + m_view->frameWidth() / 2;
    p.drawLine(now, 0, now, height());
}

void CameraSwitchTrack::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_doc)
        return;
    const int x = int(event->position().x());
    m_drag = switchNear(x);
    ++m_gesture;
    if (m_drag < 0)
        m_doc->setCurrentFrame(frameAt(x));
}

void CameraSwitchTrack::mouseMoveEvent(QMouseEvent *event)
{
    const int x = int(event->position().x());
    if (m_drag < 0) {
        setCursor(switchNear(x) >= 0 ? Qt::SizeHorCursor : Qt::ArrowCursor);
        return;
    }
    const int to = frameAt(x + m_view->frameWidth() / 2);
    if (to == m_drag || m_doc->scene().rig.cuts.contains(to))
        return;
    m_doc->modifyCameraState(
        tr("Move Camera Switch"),
        [&](CameraState &state) {
            const int camera = state.rig.cuts.take(m_drag);
            state.rig.cuts.insert(to, camera);
        },
        QStringLiteral("camera-switch-%1").arg(m_gesture));
    m_drag = to;
}

void CameraSwitchTrack::mouseReleaseEvent(QMouseEvent *)
{
    m_drag = -1;
}

QMenu *CameraSwitchTrack::menuFor(int frame, QWidget *parent)
{
    auto *menu = new QMenu(parent);
    const CameraRig &rig = m_doc->scene().rig;
    const int on = rig.cameraAt(frame);
    for (int n = 0; n < rig.cameraCount(); ++n) {
        QAction *a = menu->addAction(tr("%1 from here").arg(camera::name(n)), this,
            [this, frame, n] { cameras::switchTo(*m_doc, frame, n); });
        a->setEnabled(n != on);
    }
    menu->addAction(tr("New camera from here"), this, [this, frame] { cameras::add(*m_doc, frame); });
    menu->addSeparator();
    const auto next = rig.cuts.upperBound(frame);
    if (next != rig.cuts.cbegin()) {
        const int cut = std::prev(next).key();
        menu->addAction(tr("Remove this switch"), this,
            [this, cut] { cameras::removeSwitch(*m_doc, cut); });
    }
    if (on > 0)
        menu->addAction(tr("Delete %1").arg(camera::name(on)), this,
            [this, on] { cameras::remove(*m_doc, on); });
    return menu;
}

void CameraSwitchTrack::contextMenuEvent(QContextMenuEvent *event)
{
    if (!m_doc)
        return;
    QMenu *menu = menuFor(frameAt(event->pos().x()), this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->popup(event->globalPos());
}

WP_REGISTER_COMMAND({ "anim.newCamera", QT_TRANSLATE_NOOP("wp::Commands", "New Camera From Here"),
    "Animation", 340, {},
    [](const AppContext &c) { cameras::add(*c.doc, c.doc->currentFrame()); },
    [](const AppContext &c) { return c.doc && c.doc->scene().kind == ProjectKind::Animation; } })

} // namespace wp
