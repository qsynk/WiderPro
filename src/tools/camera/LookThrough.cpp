#include "tools/camera/LookThrough.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "render/Renderer.h"
#include "tools/camera/CameraEdit.h"

#include <QKeyEvent>
#include <QPainter>
#include <QTabletEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace wp {

LookThrough::LookThrough(CanvasView *canvas, Document *doc)
    : QWidget(canvas)
    , m_canvas(canvas)
    , m_doc(doc)
{
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::OpenHandCursor);
    setGeometry(canvas->rect());
    canvas->installEventFilter(this);
    const auto repaint = [this] { update(); };
    connect(doc, &Document::sceneChanged, this, repaint);
    connect(doc, &Document::currentFrameChanged, this, repaint);
    connect(doc, &Document::documentReset, this, [this] {
        m_drag = Drag::None;
        m_pictureRevision = ~quint64(0);
        update();
    });
}

LookThrough *LookThrough::of(const CanvasView *canvas)
{
    return canvas ? canvas->findChild<LookThrough *>(Qt::FindDirectChildrenOnly) : nullptr;
}

void LookThrough::toggle(CanvasView *canvas)
{
    if (!canvas)
        return;
    if (LookThrough *open = of(canvas)) {
        open->leave();
        return;
    }
    auto *view = new LookThrough(canvas, canvas->document());
    view->show();
    view->raise();
    view->setFocus();
}

void LookThrough::leave()
{
    hide();
    setParent(nullptr); // Gone for `of` at once
    deleteLater();
    m_canvas->removeEventFilter(this);
    m_canvas->setFocus();
    m_canvas->update();
}

QRectF LookThrough::pictureRect() const
{
    if (!m_doc)
        return {};
    const Scene &s = m_doc->scene();
    const double margin = 28;
    const double scale = std::max(0.01,
        std::min((width() - 2 * margin) / s.width, (height() - 2 * margin) / s.height));
    const QSizeF size(s.width * scale, s.height * scale);
    return { QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size };
}

void LookThrough::paintEvent(QPaintEvent *)
{
    if (!m_doc)
        return;
    QPainter p(this);
    p.fillRect(rect(), Theme::colors().dark ? QColor(12, 12, 14) : QColor(40, 40, 44));
    const QRectF at = pictureRect();
    const Scene &s = m_doc->scene();
    const double scale = at.width() / s.width * devicePixelRatioF();
    const int frame = m_doc->currentFrame();
    const QSize wanted(std::max(1, int(std::lround(s.width * scale))),
        std::max(1, int(std::lround(s.height * scale))));
    if (m_picture.size() != wanted || m_pictureRevision != m_doc->revision()
        || m_pictureFrame != frame) {
        m_picture = Renderer::renderFrame(s, frame, scale);
        m_pictureRevision = m_doc->revision();
        m_pictureFrame = frame;
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(at, m_picture);
    p.setPen(QColor(255, 255, 255, 170));
    p.drawText(QRectF(0, 0, width(), at.top()), Qt::AlignCenter,
        tr("Looking through %1, frame %2: drag to move, wheel to zoom, right drag to turn. "
           "Esc goes back.")
            .arg(camera::name(s.rig.cameraAt(frame)))
            .arg(frame + 1));
    if (camera::edgeSeen(s, frame)) {
        p.setPen(QColor(255, 120, 100));
        p.drawText(QRectF(0, at.bottom(), width(), height() - at.bottom()), Qt::AlignCenter,
            tr("The edge of the background is seen"));
    }
}

QPointF LookThrough::stageBy(const QPointF &view) const
{
    const Scene &s = m_doc->scene();
    const QTransform cam = s.cameraMatrixAt(m_doc->currentFrame());
    const double scale = pictureRect().width() / s.width;
    return cam.map(view / scale) - cam.map(QPointF());
}

void LookThrough::pressAt(const QPointF &at, Qt::MouseButton button)
{
    if (!m_doc)
        return;
    const Scene &s = m_doc->scene();
    m_drag = button == Qt::RightButton ? Drag::Turn : Drag::Move;
    m_press = at;
    m_start = { s.camera, s.rig, s.cameraShake };
    m_frame = m_doc->currentFrame();
    m_camera = s.rig.cameraAt(m_frame);
    ++m_gesture;
    setCursor(Qt::ClosedHandCursor);
}

void LookThrough::moveTo(const QPointF &at)
{
    if (m_drag == Drag::None || !m_doc || QLineF(m_press, at).length() < 1)
        return;
    const bool autoKey = m_doc->viewOptions().animateMode;
    const QString key = QStringLiteral("camera-look-%1").arg(m_gesture);
    // Measured with the camera as it was when the button went down.
    const LayerTransform &was = m_start.transform(m_camera);
    const Scene &s = m_doc->scene();
    const double zoom = was.channel(Channel::ScaleX).valueAt(m_frame);
    QTransform turn;
    turn.rotate(was.channel(Channel::Rotation).valueAt(m_frame));
    // The picture stays under the hand, so the camera goes the other way.
    const QPointF by = -turn.map((at - m_press) * (zoom * s.width / pictureRect().width()));
    m_doc->modifyCameraState(
        m_drag == Drag::Turn ? tr("Turn Camera") : tr("Move Camera"),
        [&](CameraState &state) {
            state = m_start;
            if (m_drag == Drag::Turn)
                cameraedit::turn(state, m_camera, m_frame, (at.x() - m_press.x()) * 0.2, autoKey);
            else
                cameraedit::move(state, s, m_camera, m_frame, by, autoKey);
        },
        key);
}

void LookThrough::release()
{
    m_drag = Drag::None;
    setCursor(Qt::OpenHandCursor);
}

void LookThrough::zoomBy(double steps, const QPointF &at)
{
    if (!m_doc || steps == 0)
        return;
    const Scene &s = m_doc->scene();
    const int frame = m_doc->currentFrame();
    const int camera = s.rig.cameraAt(frame);
    const bool autoKey = m_doc->viewOptions().animateMode;
    const double factor = std::pow(1.1, -steps);
    // What is under the pointer stays there.
    const QPointF off = stageBy(at - pictureRect().center());
    m_doc->modifyCameraState(
        tr("Zoom Camera"),
        [&](CameraState &state) {
            cameraedit::resize(state, camera, frame, factor, autoKey);
            cameraedit::move(state, s, camera, frame, off * (1 - factor), autoKey);
        },
        QStringLiteral("camera-look-zoom-%1").arg(m_gesture));
}

void LookThrough::mousePressEvent(QMouseEvent *event)
{
    setFocus();
    pressAt(event->position(), event->button());
}

void LookThrough::mouseMoveEvent(QMouseEvent *event)
{
    moveTo(event->position());
}

void LookThrough::mouseReleaseEvent(QMouseEvent *)
{
    release();
}

void LookThrough::wheelEvent(QWheelEvent *event)
{
    zoomBy(event->angleDelta().y() / 120.0, event->position());
    event->accept();
}

void LookThrough::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape) {
        leave();
        return;
    }
    QWidget::keyPressEvent(event);
}

bool LookThrough::event(QEvent *event)
{
    switch (event->type()) {
    case QEvent::ShortcutOverride:
        if (static_cast<QKeyEvent *>(event)->key() == Qt::Key_Escape) {
            event->accept();
            return true;
        }
        break;
    // The pen holds the camera like the mouse does.
    case QEvent::TabletPress:
        pressAt(static_cast<QTabletEvent *>(event)->position(), Qt::LeftButton);
        event->accept();
        return true;
    case QEvent::TabletMove:
        moveTo(static_cast<QTabletEvent *>(event)->position());
        event->accept();
        return true;
    case QEvent::TabletRelease:
        release();
        event->accept();
        return true;
    default:
        break;
    }
    return QWidget::event(event);
}

bool LookThrough::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_canvas && event->type() == QEvent::Resize)
        setGeometry(m_canvas->rect());
    return QWidget::eventFilter(watched, event);
}

WP_REGISTER_COMMAND({ "view.lookThroughCamera",
    QT_TRANSLATE_NOOP("wp::Commands", "Look Through the Camera"), "View", 257, "Shift+V",
    [](const AppContext &c) { LookThrough::toggle(c.canvas); }, {},
    [](const AppContext &c) { return LookThrough::of(c.canvas) != nullptr; },
    "tools/camera" })

} // namespace wp
