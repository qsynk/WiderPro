#include "tools/camera/CameraInset.h"

#include "app/CommandRegistry.h"
#include "app/Theme.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/camera/LookThrough.h"
#include "widgets/kit/Kit.h"

#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

namespace wp {

CameraInset::CameraInset(CanvasView *canvas, Document *doc)
    : QWidget(canvas)
    , m_canvas(canvas)
    , m_doc(doc)
{
    setToolTip(tr("What the camera sees. Click to look through it."));
    setCursor(Qt::PointingHandCursor);
    // Not with every dab of a stroke: a few times a second is enough.
    m_timer.setSingleShot(true);
    m_timer.setInterval(120);
    connect(&m_timer, &QTimer::timeout, this, &CameraInset::refresh);
    connect(doc, &Document::sceneChanged, this, &CameraInset::later);
    connect(doc, &Document::currentFrameChanged, this, &CameraInset::later);
    connect(doc, &Document::documentReset, this, &CameraInset::later);
    canvas->installEventFilter(this);
    place();
    refresh();
}

CameraInset *CameraInset::of(const CanvasView *canvas)
{
    return canvas ? canvas->findChild<CameraInset *>(Qt::FindDirectChildrenOnly) : nullptr;
}

void CameraInset::toggle(CanvasView *canvas)
{
    if (!canvas)
        return;
    if (CameraInset *open = of(canvas)) {
        canvas->removeEventFilter(open);
        open->hide();
        open->setParent(nullptr);
        open->deleteLater();
        return;
    }
    (new CameraInset(canvas, canvas->document()))->show();
}

void CameraInset::later()
{
    if (!m_timer.isActive())
        m_timer.start(); // Also during playback: it shows every few frames
}

void CameraInset::place()
{
    if (!m_doc)
        return;
    const Scene &s = m_doc->scene();
    const int width = std::clamp(m_canvas->width() / 4, kit::px(160), kit::px(360));
    const int height = std::max(1, int(width * double(s.height) / s.width));
    const int margin = kit::px(12);
    setGeometry(margin, m_canvas->height() - height - margin, width, height);
}

void CameraInset::refresh()
{
    m_timer.stop();
    if (!m_doc)
        return;
    place();
    const Scene &s = m_doc->scene();
    const int frame = m_doc->currentFrame();
    m_picture = Renderer::renderFrame(s, frame, width() * devicePixelRatioF() / s.width);
    m_label = s.rig.cameraCount() > 1 ? camera::name(s.rig.cameraAt(frame)) : tr("Camera view");
    m_edge = camera::edgeSeen(s, frame);
    update();
}

void CameraInset::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.drawImage(rect(), m_picture);
    p.setPen(QPen(m_edge ? QColor(220, 60, 45) : Theme::colors().accent, m_edge ? 3 : 2));
    p.drawRect(rect().adjusted(1, 1, -1, -1));
    const QString text = m_edge ? tr("Edge of the background") : m_label;
    const QFontMetrics fm(p.font());
    const QRect tag(2, 2, fm.horizontalAdvance(text) + 12, fm.height() + 4);
    p.fillRect(tag, m_edge ? QColor(200, 50, 40, 230) : QColor(0, 0, 0, 150));
    p.setPen(Qt::white);
    p.drawText(tag, Qt::AlignCenter, text);
}

void CameraInset::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()))
        LookThrough::toggle(m_canvas);
}

bool CameraInset::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_canvas && event->type() == QEvent::Resize) {
        place();
        later();
    }
    return QWidget::eventFilter(watched, event);
}

WP_REGISTER_COMMAND({ "view.cameraView", QT_TRANSLATE_NOOP("wp::Commands", "Camera View Picture"),
    "View", 258, {}, [](const AppContext &c) { CameraInset::toggle(c.canvas); }, {},
    [](const AppContext &c) { return CameraInset::of(c.canvas) != nullptr; } })

} // namespace wp
