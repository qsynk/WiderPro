#include "tools/camera/CameraTool.h"

#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "tools/ToolRegistry.h"
#include "tools/camera/CameraEdit.h"
#include "tools/camera/CameraOptions.h"

#include "tools/ToolManager.h"

#include <QKeyEvent>
#include <QMenu>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace wp {

namespace {
    constexpr double kReach = 11; // View pixels around a handle
    constexpr double kStalk = 30; // From the frame to the turn handle

    bool near(const QPointF &a, const QPointF &b, double by = kReach)
    {
        return QLineF(a, b).length() <= by;
    }

    double angleOf(const QPointF &v) { return std::atan2(v.y(), v.x()) * 180.0 / 3.14159265358979323846; }

    QVector<int> keyFramesOf(const LayerTransform &t)
    {
        QVector<int> out;
        for (const int f : t.keyFrames())
            out.push_back(f);
        return out;
    }

    const LayerTransform &moveOf(const Scene &s, int camera)
    {
        return camera > 0 && camera <= s.rig.others.size() ? s.rig.others[camera - 1].move : s.camera;
    }

    // A label on a dark pill, readable over any drawing.
    void pill(QPainter &p, const QPointF &at, const QString &text, const QColor &fill,
        Qt::Alignment align = Qt::AlignLeft | Qt::AlignBottom)
    {
        const QFontMetricsF fm(p.font());
        QRectF box(0, 0, fm.horizontalAdvance(text) + 12, fm.height() + 4);
        box.moveBottomLeft(at);
        if (align & Qt::AlignHCenter)
            box.translate(-box.width() / 2, 0);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawRoundedRect(box, box.height() / 2, box.height() / 2);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, text);
    }
}

int CameraTool::activeCamera() const
{
    return document()->scene().rig.cameraAt(document()->currentFrame());
}

void CameraTool::activate()
{
    m_drag = {};
    m_pathRevision = ~quint64(0);
    // A frame that fills the canvas leaves nothing to take hold of: step back.
    const QRectF frame = frameInView().boundingRect();
    const double fill = std::max(frame.width() / std::max(1, canvas()->width()),
        frame.height() / std::max(1, canvas()->height()));
    if (fill > 0.82 && fill < 1.4)
        canvas()->setZoom(canvas()->zoom() * 0.75 / fill);
    requestRepaint();
}

void CameraTool::deactivate()
{
    setPicking(false);
    cancel();
    m_cursor = Qt::ArrowCursor;
}

QPolygonF CameraTool::frameInView() const
{
    const Scene &s = document()->scene();
    const QTransform t = s.cameraMatrixAt(document()->currentFrame()) * canvas()->stageToView();
    const QRectF r = s.cameraRect();
    return QPolygonF { t.map(r.topLeft()), t.map(r.topRight()), t.map(r.bottomRight()),
        t.map(r.bottomLeft()) };
}

QPointF CameraTool::turnHandle() const
{
    const QPolygonF q = frameInView();
    const QPointF top = (q[0] + q[1]) / 2, bottom = (q[2] + q[3]) / 2;
    const QLineF up(bottom, top);
    if (up.length() <= 0)
        return top;
    const QPointF out = (top - bottom) / up.length() * kStalk;
    // Inside the frame when outside would be off the canvas.
    return QRectF(canvas()->rect()).adjusted(8, 8, -8, -8).contains(top + out) ? top + out
                                                                             : top - out;
}

void CameraTool::refreshPath(int camera) const
{
    const Document &doc = *document();
    if (m_pathRevision == doc.revision() && m_pathCamera == camera
        && m_path.size() == doc.scene().frameCount)
        return;
    const Scene &s = doc.scene();
    m_path.resize(s.frameCount);
    for (int f = 0; f < s.frameCount; ++f)
        m_path[f] = camera::pose(s, camera, f, false).map(QPointF());
    m_pathRevision = doc.revision();
    m_pathCamera = camera;
}

QPointF CameraTool::keyInView(int frame) const
{
    const int camera = activeCamera();
    return canvas()->stageToView().map(
        camera::pose(document()->scene(), camera, frame, false).map(QPointF()));
}

CameraTool::Hit CameraTool::hitTest(const QPointF &at) const
{
    const Scene &s = document()->scene();
    const QPolygonF q = frameInView();
    for (int i = 0; i < 4; ++i)
        if (near(at, q[i]))
            return { Part::Corner, i };
    if (near(at, turnHandle()))
        return { Part::Turn, 0 };
    const int camera = activeCamera();
    const int now = document()->currentFrame();
    const QVector<int> keys = keyFramesOf(moveOf(s, camera));
    // The key of this frame first: they may lie on top of each other.
    if (keys.contains(now) && near(at, keyInView(now), 8))
        return { Part::Key, now };
    for (const int k : keys)
        if (k < s.frameCount && near(at, keyInView(k), 8))
            return { Part::Key, k };
    const CameraFollow &follow = s.rig.followOf(camera);
    if (follow.target == CameraFollow::Target::Points)
        for (auto it = follow.points.cbegin(); it != follow.points.cend(); ++it)
            if (near(at, canvas()->stageToView().map(it.value()), 8))
                return { Part::Point, it.key() };
    if (q.containsPoint(at, Qt::OddEvenFill))
        return { Part::Inside, 0 };
    return {};
}

void CameraTool::begin(const Hit &hit, const ToolEvent &e)
{
    const Scene &s = document()->scene();
    m_drag = hit;
    m_changed = false;
    m_frame = document()->currentFrame();
    m_camera = activeCamera();
    m_start = { s.camera, s.rig, s.cameraShake };
    m_press = e.stagePos;
    m_centre = s.cameraMatrixAt(m_frame).map(QPointF());
    ++m_gesture;
}

void CameraTool::setPicking(bool on)
{
    if (m_picking == on)
        return;
    m_picking = on;
    m_drag = {};
    m_cursor = on ? Qt::CrossCursor : Qt::ArrowCursor;
    if (canvas() && toolManager() && toolManager()->currentTool() == this)
        canvas()->setCursor(m_cursor);
    if (on)
        showMessage(tr("Click what the camera should follow, or drag a box around it. Esc ends."));
    emit pickingChanged(on);
    requestRepaint();
}

void CameraTool::setShowNeeded(bool on)
{
    m_showNeeded = on;
    m_neededRevision = ~quint64(0);
    requestRepaint();
}

// The picture that closes the shot: the current layer when it is large, else the
// background.
const Layer *CameraTool::neededFor() const
{
    const Document &doc = *document();
    const Scene &s = doc.scene();
    const Layer *current = doc.currentLayer();
    if (current) {
        const QRectF r = camera::layerBounds(*current, doc.currentFrame());
        if (r.width() >= s.width * 0.98 && r.height() >= s.height * 0.98)
            return current;
    }
    const Layer *back = camera::background(s, doc.currentFrame());
    return back ? back : current;
}

QRectF CameraTool::neededArea() const
{
    const Document &doc = *document();
    const Layer *layer = neededFor();
    const Uid uid = layer ? layer->uid : 0;
    if (m_neededRevision != doc.revision() || m_neededLayer != uid) {
        m_needed = camera::seenArea(
            doc.scene(), layer ? camera::depthOf(*layer, doc.currentFrame()) : 0.0);
        m_neededRevision = doc.revision();
        m_neededLayer = uid;
    }
    return m_needed;
}

void CameraTool::pick(const QPointF &from, const QPointF &to)
{
    const Scene &s = document()->scene();
    const int frame = document()->currentFrame();
    const int camera = activeCamera();
    const QRectF dragged = QRectF(from, to).normalized();
    const bool boxed = dragged.width() * canvas()->viewScale() > 6
        && dragged.height() * canvas()->viewScale() > 6;
    const QPointF at = boxed ? dragged.center() : from;

    // The layer that was clicked on, when the current one has art there.
    Uid layer = 0;
    QPointF flat = at;
    QSizeF size = boxed ? dragged.size() : QSizeF();
    if (const Layer *l = document()->currentLayer(); l && l->isDrawingLayer()) {
        const QTransform depth = camera::parallax(s, frame, camera::depthOf(*l, frame));
        const QPointF there = depth.inverted().map(at);
        const QRectF ink = camera::layerBounds(*l, frame);
        if (ink.adjusted(-8, -8, 8, 8).contains(there)) {
            layer = l->uid;
            flat = there;
            // A drawing much smaller than the frame is the thing itself.
            if (!boxed && ink.width() < s.width / 2.0 && ink.height() < s.height / 2.0)
                size = ink.size() + QSizeF(12, 12);
        }
    }
    document()->modifyCameraState(tr("Mark What to Follow"), [&](CameraState &state) {
        CameraFollow &f = state.rig.followOf(camera);
        if (f.target != CameraFollow::Target::Points)
            f.points.clear();
        f.target = CameraFollow::Target::Points;
        f.enabled = true;
        f.layer = layer;
        if (!size.isEmpty())
            f.box = size.expandedTo(QSizeF(8, 8));
        f.points.insert(frame, flat);
    });
}

void CameraTool::press(const ToolEvent &e)
{
    if (m_picking && e.button == Qt::LeftButton) {
        m_drag = { Part::Pick, 0 };
        m_press = m_pickTo = e.stagePos;
        return;
    }
    const Hit hit = hitTest(e.viewPos);
    if (e.button == Qt::RightButton) {
        if (hit.part == Part::Key) {
            QMenu *menu = keyMenu(hit.frame, canvas());
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(canvas()->mapToGlobal(e.viewPos.toPoint()));
        } else if (hit.part == Part::Point) {
            auto *menu = new QMenu(canvas());
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->addAction(tr("Remove point"), this, [this, camera = activeCamera(), f = hit.frame] {
                document()->modifyCameraState(tr("Remove Followed Point"),
                    [&](CameraState &s) { s.rig.followOf(camera).points.remove(f); });
            });
            menu->popup(canvas()->mapToGlobal(e.viewPos.toPoint()));
        }
        return;
    }
    if (e.button != Qt::LeftButton || hit.part == Part::None)
        return;
    begin(hit, e);
}

void CameraTool::apply(const ToolEvent &e)
{
    Document &doc = *document();
    const bool autoKey = doc.viewOptions().animateMode;
    const QPointF by = e.stagePos - m_press;
    const QString key = QStringLiteral("camera-drag-%1").arg(m_gesture);
    QString text = tr("Move Camera");
    std::function<void(CameraState &)> change;
    switch (m_drag.part) {
    case Part::Inside: {
        QPointF shift = by;
        if (e.modifiers & Qt::ShiftModifier)
            (std::abs(by.x()) > std::abs(by.y()) ? shift.ry() : shift.rx()) = 0;
        change = [&, shift](CameraState &s) {
            cameraedit::move(s, doc.scene(), m_camera, m_frame, shift, autoKey);
        };
        break;
    }
    case Part::Corner: {
        const double before = QLineF(m_centre, m_press).length();
        if (before < 1e-6)
            return;
        const double factor = std::max(1e-3, QLineF(m_centre, e.stagePos).length()) / before;
        text = tr("Zoom Camera");
        change = [&, factor](CameraState &s) {
            cameraedit::resize(s, m_camera, m_frame, factor, autoKey);
        };
        break;
    }
    case Part::Turn: {
        double degrees = angleOf(e.stagePos - m_centre) - angleOf(m_press - m_centre);
        degrees = std::remainder(degrees, 360.0);
        if (e.modifiers & Qt::ShiftModifier)
            degrees = std::round(degrees / 15) * 15;
        text = tr("Turn Camera");
        change = [&, degrees](CameraState &s) {
            cameraedit::turn(s, m_camera, m_frame, degrees, autoKey);
        };
        break;
    }
    case Part::Key:
        text = tr("Move Camera Key");
        change = [&, by](CameraState &s) {
            LayerTransform &t = s.transform(m_camera);
            for (const Channel c : { Channel::PosX, Channel::PosY }) {
                AnimatedValue &v = t.channel(c);
                v.setKey(m_drag.frame,
                    v.valueAt(m_drag.frame) + (c == Channel::PosX ? by.x() : by.y()));
            }
        };
        break;
    case Part::Point:
        text = tr("Move Followed Point");
        change = [&, by](CameraState &s) {
            QPointF &p = s.rig.followOf(m_camera).points[m_drag.frame];
            p += by;
        };
        break;
    case Part::None:
    case Part::Pick:
        return;
    }
    m_changed = true;
    doc.modifyCameraState(
        text,
        [&](CameraState &s) {
            s = m_start; // Always from where the gesture began
            change(s);
        },
        key);
}

void CameraTool::move(const ToolEvent &e)
{
    if (m_drag.part == Part::None)
        return;
    if (m_drag.part == Part::Pick) {
        m_pickTo = e.stagePos;
        requestRepaint();
        return;
    }
    if (!m_changed && QLineF(canvas()->stageToView().map(m_press), e.viewPos).length() < 2)
        return; // A click changes nothing
    apply(e);
}

void CameraTool::release(const ToolEvent &e)
{
    if (m_drag.part == Part::Pick)
        pick(m_press, e.stagePos);
    if (m_drag.part == Part::Key && !m_changed)
        document()->setCurrentFrame(m_drag.frame); // A click on a key goes there
    m_drag = {};
    requestRepaint();
}

void CameraTool::cancel()
{
    if (m_drag.part != Part::None && m_changed && document())
        document()->undoStack()->undo();
    m_drag = {};
    m_changed = false;
}

void CameraTool::hover(const ToolEvent &e)
{
    if (m_picking)
        return;
    const Hit hit = hitTest(e.viewPos);
    Qt::CursorShape shape = Qt::ArrowCursor;
    switch (hit.part) {
    case Part::Inside:
        shape = Qt::SizeAllCursor;
        break;
    case Part::Corner:
        shape = hit.frame % 2 ? Qt::SizeBDiagCursor : Qt::SizeFDiagCursor;
        break;
    case Part::Turn:
        shape = Qt::CrossCursor;
        break;
    case Part::Pick:
    case Part::Key:
    case Part::Point:
        shape = Qt::PointingHandCursor;
        break;
    case Part::None:
        break;
    }
    if (m_cursor.shape() != shape) {
        m_cursor = shape;
        canvas()->setCursor(m_cursor);
    }
}

bool CameraTool::wheel(const ToolEvent &e, double steps)
{
    if (!frameInView().containsPoint(e.viewPos, Qt::OddEvenFill))
        return false; // Outside the frame the wheel still zooms the view
    if (!m_wheelClock.isValid() || m_wheelClock.elapsed() > 700)
        ++m_wheel;
    m_wheelClock.restart();
    Document &doc = *document();
    const int camera = activeCamera(), frame = doc.currentFrame();
    const bool autoKey = doc.viewOptions().animateMode;
    doc.modifyCameraState(
        tr("Zoom Camera"),
        [&](CameraState &s) {
            cameraedit::resize(s, camera, frame, std::pow(1.1, -steps), autoKey);
        },
        QStringLiteral("camera-wheel-%1").arg(m_wheel));
    return true;
}

bool CameraTool::wantsKey(const QKeyEvent *e) const
{
    return e->key() == Qt::Key_Escape && (m_drag.part != Part::None || m_picking);
}

bool CameraTool::keyPress(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && m_drag.part != Part::None) {
        cancel();
        return true;
    }
    if (e->key() == Qt::Key_Escape && m_picking) {
        setPicking(false);
        return true;
    }
    return false;
}

QMenu *CameraTool::keyMenu(int frame, QWidget *parent)
{
    auto *menu = new QMenu(parent);
    const int camera = activeCamera();
    // Every channel that has a key here, so the move stays one move.
    const auto change = [this, camera, frame](const QString &text,
                            const std::function<void(AnimatedValue &)> &fn) {
        document()->modifyCameraState(text, [&](CameraState &s) {
            for (const Channel c : { Channel::PosX, Channel::PosY, Channel::ScaleX, Channel::ScaleY,
                     Channel::Rotation }) {
                AnimatedValue &v = s.transform(camera).channel(c);
                if (v.hasKey(frame))
                    fn(v);
            }
        });
    };
    const auto interpolation = [change, frame](const QString &text, Interpolation interp) {
        change(text, [=](AnimatedValue &v) {
            Keyframe k = *v.key(frame);
            k.interp = interp;
            k.autoTangents = true;
            v.setKey(k);
        });
    };
    menu->addAction(tr("Ease in and out"), this, [change, frame, this] {
        change(tr("Ease Camera Key"), [=](AnimatedValue &v) {
            // Flat at the key: the camera slows down to it and starts softly.
            Keyframe k = *v.key(frame);
            const int prev = v.previousKeyFrame(frame), next = v.nextKeyFrame(frame);
            k.interp = Interpolation::Smooth;
            k.autoTangents = false;
            k.inHandle = QPointF(prev >= 0 ? -(frame - prev) * 0.42 : 0, 0);
            k.outHandle = QPointF(next >= 0 ? (next - frame) * 0.42 : 0, 0);
            v.setKey(k);
            if (prev >= 0 && v.key(prev)->interp != Interpolation::Smooth)
                v.setInterpolation(prev, Interpolation::Smooth);
        });
    });
    menu->addAction(tr("Smooth"), this,
        [interpolation, this] { interpolation(tr("Smooth Camera Key"), Interpolation::Smooth); });
    menu->addAction(tr("Straight"), this,
        [interpolation, this] { interpolation(tr("Straight Camera Key"), Interpolation::Linear); });
    menu->addAction(tr("Hold"), this,
        [interpolation, this] { interpolation(tr("Hold Camera Key"), Interpolation::Constant); });
    menu->addSeparator();
    menu->addAction(tr("Copy to this frame"), this, [this, camera, frame] {
        const int now = document()->currentFrame();
        document()->modifyCameraState(tr("Copy Camera Key"), [&](CameraState &s) {
            for (const Channel c : { Channel::PosX, Channel::PosY, Channel::ScaleX, Channel::ScaleY,
                     Channel::Rotation }) {
                AnimatedValue &v = s.transform(camera).channel(c);
                v.setKey(now, v.valueAt(frame));
            }
        });
    });
    menu->addAction(tr("Delete key"), this, [change, frame, this] {
        change(tr("Delete Camera Key"), [=](AnimatedValue &v) { v.removeKey(frame); });
    });
    return menu;
}

void CameraTool::paintOverlay(QPainter &p, const CanvasView &view)
{
    const Scene &s = document()->scene();
    const int now = document()->currentFrame();
    const int camera = activeCamera();
    const QTransform s2v = view.stageToView();
    const QColor accent = Theme::colors().accent;
    const QColor key(255, 169, 48);
    const QPolygonF q = frameInView();

    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    if (!document()->viewOptions().showCameraMask) {
        QPainterPath outside, inside;
        outside.addRect(view.rect());
        inside.addPolygon(q);
        inside.closeSubpath();
        p.fillPath(outside.subtracted(inside), QColor(0, 0, 0, 100));
    }

    // Thirds and the centre.
    const QTransform cam = s.cameraMatrixAt(now) * s2v;
    const QRectF r = s.cameraRect();
    p.setPen(QPen(QColor(accent.red(), accent.green(), accent.blue(), 80), 1));
    for (const double f : { -1.0 / 6, 1.0 / 6 }) {
        p.drawLine(cam.map(QLineF(f * r.width(), r.top(), f * r.width(), r.bottom())));
        p.drawLine(cam.map(QLineF(r.left(), f * r.height(), r.right(), f * r.height())));
    }
    const QPointF centre = cam.map(QPointF());
    p.setPen(QPen(accent, 1.4));
    p.drawLine(centre - QPointF(7, 0), centre + QPointF(7, 0));
    p.drawLine(centre - QPointF(0, 7), centre + QPointF(0, 7));

    // The frame with its handles.
    p.setPen(QPen(accent, 2));
    p.setBrush(Qt::NoBrush);
    p.drawPolygon(q);
    const QPointF handle = turnHandle();
    p.setPen(QPen(accent, 1.4));
    p.drawLine((q[0] + q[1]) / 2, handle);
    p.setBrush(Qt::white);
    p.setPen(QPen(accent, 2));
    p.drawEllipse(handle, 6, 6);
    for (const QPointF &c : q)
        p.drawRect(QRectF(c - QPointF(5, 5), QSizeF(10, 10)));

    if (m_showNeeded) {
        // Where it lies on screen: like the layer itself, at its depth.
        const Layer *layer = neededFor();
        const double depth = layer ? camera::depthOf(*layer, now) : 0.0;
        const QRectF needed = neededArea();
        const QPolygonF shown
            = (camera::parallax(s, now, depth) * s2v).map(QPolygonF(needed));
        p.setPen(QPen(QColor(240, 90, 200), 1.8, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(shown);
        const QPointF corner = shown.boundingRect().bottomLeft();
        pill(p,
            QPointF(std::max(8.0, corner.x()), std::min(view.height() - 8.0, corner.y() + 24)),
            tr("%1 needs %2 × %3 px")
                .arg(layer ? layer->name : tr("The background"))
                .arg(std::ceil(needed.width()))
                .arg(std::ceil(needed.height())),
            QColor(170, 40, 140, 235));
    }

    // The other cameras, faintly, to compose against.
    for (int n = 0; n < s.rig.cameraCount() && s.rig.cameraCount() > 1; ++n) {
        if (n == camera)
            continue;
        const QTransform other = camera::pose(s, n, now, false) * s2v;
        p.setPen(QPen(QColor(200, 200, 205, 150), 1.2, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(other.map(QPolygonF(r)));
        p.drawText(other.map(r.bottomLeft()) + QPointF(6, -6), camera::name(n));
    }

    // The path: where the camera looks, one tick a frame, so speed is seen.
    refreshPath(camera);
    QPolygonF path = s2v.map(QPolygonF(m_path));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 90), 3.5));
    p.drawPolyline(path);
    p.setPen(QPen(key, 1.8));
    p.drawPolyline(path);
    p.setPen(Qt::NoPen);
    p.setBrush(key);
    QPointF last(-1e9, -1e9);
    for (const QPointF &at : path)
        if (QLineF(at, last).length() >= 4) {
            p.drawEllipse(at, 2.2, 2.2);
            last = at;
        }

    const CameraFollow &follow = s.rig.followOf(camera);
    if (m_drag.part == Part::Pick) {
        p.setPen(QPen(QColor(80, 220, 140), 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawPolygon(s2v.map(QPolygonF(QRectF(m_press, m_pickTo).normalized())));
    }
    if (follow.target == CameraFollow::Target::Points) {
        p.setPen(QPen(QColor(80, 220, 140), 2));
        p.setBrush(Qt::NoBrush);
        for (auto it = follow.points.cbegin(); it != follow.points.cend(); ++it) {
            const QPointF at = s2v.map(it.value());
            p.drawLine(at - QPointF(5, 5), at + QPointF(5, 5));
            p.drawLine(at - QPointF(5, -5), at + QPointF(5, -5));
        }
    }
    if (follow.active()) {
        if (const auto target = camera::targetAt(s, follow, now)) {
            const QPointF at = s2v.map(*target);
            p.setPen(QPen(QColor(80, 220, 140), 2));
            p.setBrush(Qt::NoBrush);
            const QSizeF box = follow.target == CameraFollow::Target::Points
                ? follow.box
                : QSizeF(24, 24) / view.viewScale();
            p.drawPolygon(s2v.map(QPolygonF(
                QRectF(*target - QPointF(box.width() / 2, box.height() / 2), box))));
            p.drawEllipse(at, 3, 3);
        }
    }

    QFont f = p.font();
    f.setPointSizeF(f.pointSizeF() * 0.9);
    p.setFont(f);
    const QVector<int> keys = keyFramesOf(moveOf(s, camera));
    QPointF labelled(-1e9, -1e9);
    for (const int k : keys) {
        if (k >= s.frameCount)
            continue;
        const QPointF at = s2v.map(m_path[k]);
        p.setPen(QPen(Qt::white, 1.4));
        p.setBrush(k == now ? accent : key);
        p.drawPolygon(QPolygonF { at + QPointF(0, -7), at + QPointF(7, 0), at + QPointF(0, 7),
            at + QPointF(-7, 0) });
        if (QLineF(at, labelled).length() > 30) {
            pill(p, at + QPointF(6, -6), QString::number(k + 1), QColor(40, 40, 44, 200));
            labelled = at;
        }
    }

    const double zoom = 100.0 / std::max(1e-6, std::abs(moveOf(s, camera).channel(Channel::ScaleX).valueAt(now)));
    QString label = tr("%1 %").arg(std::lround(zoom));
    if (s.rig.cameraCount() > 1)
        label = camera::name(camera) + QStringLiteral("  ·  ") + label;
    if (camera::followWeight(follow, s.frameCount, now) > 0)
        label += QStringLiteral("  ·  ") + tr("following");
    const QPointF corner(std::max(8.0, q[0].x()), q[0].y() - 8);
    pill(p, corner.y() < 28 ? QPointF(corner.x() + 12, std::max(8.0, q[0].y()) + 30) : corner, label, QColor(accent.red(), accent.green(), accent.blue(), 230));
    if (camera::edgeSeen(s, now))
        pill(p, (q[2] + q[3]) / 2 - QPointF(0, 10), tr("The edge of the background is seen"),
            QColor(200, 50, 40, 235), Qt::AlignHCenter);
    p.restore();
}

QWidget *CameraTool::createOptionsWidget(QWidget *parent)
{
    return new CameraOptions({ document(), toolManager(), canvas(), nullptr, nullptr }, parent);
}

WP_REGISTER_TOOL(CameraTool)

} // namespace wp
