#include "panels/navigator/NavigatorPanel.h"

#include "app/Theme.h"
#include "app/PlaybackController.h"
#include "canvas/CanvasView.h"
#include "core/Document.h"
#include "core/Scene.h"
#include "render/Renderer.h"
#include "tools/inkpaint/FillOps.h"
#include "widgets/kit/Kit.h"
#include "widgets/kit/Panel.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace wp {

namespace navigator {

    QTransform stageToThumb(const QRectF &stageRect, const QRectF &thumbRect)
    {
        QTransform t;
        if (stageRect.isEmpty() || thumbRect.isEmpty())
            return t;
        t.translate(thumbRect.left(), thumbRect.top());
        t.scale(thumbRect.width() / stageRect.width(), thumbRect.height() / stageRect.height());
        t.translate(-stageRect.left(), -stageRect.top());
        return t;
    }

    QPolygonF viewPolygon(
        const QTransform &viewToStage, const QSizeF &viewSize, const QTransform &toThumb)
    {
        const QTransform t = viewToStage * toThumb;
        return t.map(QPolygonF(QRectF(QPointF(0, 0), viewSize)));
    }

    QPointF panDeltaToCentre(
        const QTransform &stageToView, const QSizeF &viewSize, const QPointF &stagePoint)
    {
        return QPointF(viewSize.width() / 2.0, viewSize.height() / 2.0) - stageToView.map(stagePoint);
    }

} // namespace navigator

// The thumbnail area: draws the image and the view outline, handles pan gestures.
class NavigatorPanel::Thumb : public QWidget {
public:
    explicit Thumb(NavigatorPanel *owner)
        : QWidget(owner)
        , m_owner(owner)
    {
        setMinimumHeight(kit::px(110));
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
        setCursor(Qt::OpenHandCursor);
        setToolTip(tr("Drag to move the view, turn the wheel to zoom"));
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        const ThemeColors &c = Theme::colors();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), c.pasteboard);
        const QRectF r = m_owner->thumbRect();
        if (r.isEmpty())
            return;
        p.fillRect(r, Qt::white);
        if (!m_owner->m_image.isNull())
            p.drawImage(r, m_owner->m_image);
        p.setPen(QPen(c.border, 1));
        p.setBrush(Qt::NoBrush);
        p.drawRect(r.adjusted(-0.5, -0.5, 0.5, 0.5));
        const QPolygonF poly = m_owner->viewOutline();
        if (poly.isEmpty())
            return;
        p.save();
        p.setClipRect(rect());
        // Dim what is outside the view, outline the view.
        QPainterPath outside;
        outside.addRect(r);
        QPainterPath inside;
        inside.addPolygon(poly);
        inside.closeSubpath();
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 70));
        p.drawPath(outside.subtracted(inside));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(255, 255, 255, 200), 3));
        p.drawPolygon(poly);
        p.setPen(QPen(QColor(230, 40, 60), 1.5));
        p.drawPolygon(poly);
        p.restore();
    }
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton) {
            setCursor(Qt::ClosedHandCursor);
            m_owner->panToThumbPoint(e->position());
        }
    }
    void mouseMoveEvent(QMouseEvent *e) override
    {
        if (e->buttons() & Qt::LeftButton)
            m_owner->panToThumbPoint(e->position());
    }
    void mouseReleaseEvent(QMouseEvent *) override { setCursor(Qt::OpenHandCursor); }
    void wheelEvent(QWheelEvent *e) override
    {
        const int delta = e->angleDelta().y();
        if (delta)
            m_owner->zoomBy(delta > 0 ? 1 : -1);
        e->accept();
    }
    void resizeEvent(QResizeEvent *) override { m_owner->scheduleRender(); }

private:
    NavigatorPanel *m_owner;
};

NavigatorPanel::NavigatorPanel(const AppContext &ctx, QWidget *parent)
    : QWidget(parent)
    , m_canvas(ctx.canvas)
    , m_doc(ctx.doc)
{
    setObjectName(QStringLiteral("navigatorPanel"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto *bar = new kit::PanelBar(this);
    if (PlaybackController *play = ctx.playback) {
        auto *button = bar->add(QStringLiteral("actions/play"), tr("Play or stop"),
            [play]() { play->toggle(); });
        button->setObjectName(QStringLiteral("navigatorPlay"));
        connect(play, &PlaybackController::playingChanged, button, [button](bool on) {
            button->setIconName(on ? QStringLiteral("actions/pause") : QStringLiteral("actions/play"));
        });
        bar->addGap();
    }
    bar->add(QStringLiteral("actions/fit"), tr("Fit the frame in the view"), [this]() {
        if (m_canvas)
            m_canvas->resetView();
    });
    m_flip = bar->addToggle(QStringLiteral("actions/mirror"), tr("Mirror the view"), false,
        [this](bool on) {
            if (m_canvas)
                m_canvas->setMirrored(on);
        });
    bar->add(QStringLiteral("cspui/reset-rotation"), tr("Turn the view upright"), [this]() {
        if (m_canvas)
            m_canvas->resetRotation();
    });
    m_valueCheck = bar->addRight(QStringLiteral("actions/greyscale"),
        tr("Greyscale\nCompare light and dark here while painting in colour."));
    m_valueCheck->setCheckable(true);
    m_valueCheck->setObjectName(QStringLiteral("navigatorValueCheck"));
    connect(m_valueCheck, &QAbstractButton::toggled, this, &NavigatorPanel::renderThumbnail);
    v->addWidget(bar);

    m_thumb = new Thumb(this);
    v->addWidget(m_thumb, 1);

    auto *below = new QVBoxLayout;
    below->setContentsMargins(kit::px(8), kit::px(4), kit::px(8), kit::px(8));
    below->setSpacing(kit::px(4));
    m_zoomBar = new kit::SliderBar(tr("Zoom"), 2, 6400, 100, 0, this);
    m_zoomBar->setSuffix(QStringLiteral(" %"));
    m_zoomBar->setCurve(4.0);
    m_zoomBar->setDefaultValue(100);
    below->addWidget(m_zoomBar);
    m_rotBar = new kit::SliderBar(tr("Angle"), -180, 180, 0, 0, this);
    m_rotBar->setSuffix(QStringLiteral("\u00b0"));
    m_rotBar->setDefaultValue(0);
    below->addWidget(m_rotBar);
    v->addLayout(below);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(250);
    connect(&m_debounce, &QTimer::timeout, this, &NavigatorPanel::renderInBackground);
    connect(&m_render, &QFutureWatcher<QImage>::finished, this, [this] {
        if (m_render.isCanceled())
            return;
        showImage(m_render.result());
        if (m_dirty && isVisible())
            m_debounce.start();
    });

    if (m_doc) {
        connect(m_doc, &Document::sceneChanged, this, &NavigatorPanel::scheduleRender);
        connect(m_doc, &Document::currentFrameChanged, this, &NavigatorPanel::scheduleRender);
        connect(m_doc, &Document::documentReset, this, &NavigatorPanel::scheduleRender);
        connect(m_doc, &Document::cameraChanged, this, &NavigatorPanel::scheduleRender);
    }
    if (m_canvas) {
        connect(m_canvas, &CanvasView::viewChanged, this, [this]() {
            syncControls();
            m_thumb->update();
        });
        connect(m_zoomBar, &kit::SliderBar::valueChanged, this, [this](double percent) {
            if (m_canvas)
                m_canvas->setZoom(percent / 100.0);
        });
        connect(m_rotBar, &kit::SliderBar::valueChanged, this, [this](double degrees) {
            if (m_canvas)
                m_canvas->setRotation(degrees);
        });
    }
    connect(ThemeNotifier::instance(), &ThemeNotifier::themeChanged, this, [this]() {
        m_thumb->update();
    });
    syncControls();
    scheduleRender();
}

QAbstractButton *NavigatorPanel::flipButton() const
{
    return m_flip;
}

void NavigatorPanel::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    if (m_dirty)
        m_debounce.start();
}

QRectF NavigatorPanel::stageRect() const
{
    if (!m_doc)
        return {};
    // The thumbnail is the rendered output frame, i.e. output pixel space: always an upright
    // rectangle, whatever the camera's rotation is.
    const Scene &s = m_doc->scene();
    return QRectF(0, 0, s.width, s.height);
}

QTransform NavigatorPanel::stageToOutput() const
{
    if (!m_doc)
        return {};
    return m_doc->scene().cameraToOutput(m_doc->currentFrame());
}

QRectF NavigatorPanel::thumbRect() const
{
    const QRectF stage = stageRect();
    if (stage.isEmpty() || !m_thumb)
        return {};
    const QRectF avail = QRectF(m_thumb->rect()).adjusted(6, 6, -6, -6);
    if (avail.width() < 4 || avail.height() < 4)
        return {};
    const double k = std::min(avail.width() / stage.width(), avail.height() / stage.height());
    QRectF r(0, 0, stage.width() * k, stage.height() * k);
    r.moveCenter(avail.center());
    return r;
}

QPolygonF NavigatorPanel::viewOutline() const
{
    if (!m_canvas)
        return {};
    return navigator::viewPolygon(m_canvas->viewToStage() * stageToOutput(),
        QSizeF(m_canvas->size()), navigator::stageToThumb(stageRect(), thumbRect()));
}

void NavigatorPanel::zoomBy(int steps)
{
    if (!m_canvas)
        return;
    steps > 0 ? m_canvas->zoomIn() : m_canvas->zoomOut();
}

void NavigatorPanel::panToThumbPoint(const QPointF &p)
{
    if (!m_canvas)
        return;
    const QTransform toThumb = navigator::stageToThumb(stageRect(), thumbRect());
    if (!toThumb.isInvertible())
        return;
    const QTransform toOutput = stageToOutput();
    if (!toOutput.isInvertible())
        return;
    const QPointF stagePt = toOutput.inverted().map(toThumb.inverted().map(p));
    m_canvas->panBy(navigator::panDeltaToCentre(
        m_canvas->stageToView(), QSizeF(m_canvas->size()), stagePt));
}

void NavigatorPanel::scheduleRender()
{
    m_dirty = true;
    // A continuous stream of playback frames must not postpone the preview forever.
    if (isVisible()) {
        if (!m_debounce.isActive())
            m_debounce.start();
    } else {
        m_thumb->update();
    }
}

double NavigatorPanel::renderScale() const
{
    return thumbRect().width() * devicePixelRatioF() / std::max(1, m_doc->scene().width);
}

// The whole frame with its effects can take long, and playback asks for it
// again and again. Draw it from a copy on another thread, one at a time.
void NavigatorPanel::renderInBackground()
{
    if (!m_doc || thumbRect().isEmpty() || m_render.isRunning())
        return; // Still dirty: runs again when the current one is ready
    // Not while one draws or moves the view; and the copy below would share the
    // pictures with the pen, which then had to copy them at its next dab.
    if (CanvasView::anyBusy()) {
        m_debounce.start();
        return;
    }
    m_dirty = false;
    const int frame = m_doc->currentFrame();
    std::shared_ptr<Scene> copy = m_doc->scene().snapshotForFrame(frame);
    fillops::detachScenePaths(*copy);
    m_render.setFuture(QtConcurrent::run([copy, frame, scale = renderScale()] {
        return Renderer::renderFrame(*copy, frame, scale);
    }));
}

void NavigatorPanel::renderThumbnail()
{
    m_debounce.stop();
    m_dirty = false;
    if (!m_doc)
        return;
    if (thumbRect().isEmpty()) {
        m_image = QImage();
        return;
    }
    showImage(Renderer::renderFrame(m_doc->scene(), m_doc->currentFrame(), renderScale()));
}

void NavigatorPanel::showImage(QImage image)
{
    m_image = std::move(image);
    if (m_valueCheck->isChecked()) {
        // Rec. 709 luma is linear in the premultiplied channels. Preserve alpha.
        for (int y = 0; y < m_image.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(m_image.scanLine(y));
            for (int x = 0; x < m_image.width(); ++x) {
                const QRgb p = row[x];
                const int v = (2126 * qRed(p) + 7152 * qGreen(p) + 722 * qBlue(p) + 5000) / 10000;
                row[x] = qRgba(v, v, v, qAlpha(p));
            }
        }
    }
    m_image.setDevicePixelRatio(devicePixelRatioF());
    m_thumb->update();
}

void NavigatorPanel::syncControls()
{
    if (!m_canvas)
        return;
    m_zoomBar->setValue(std::round(m_canvas->zoom() * 100));
    const int rot = int(std::lround(m_canvas->rotation()));
    m_rotBar->setValue(((rot + 180) % 360 + 360) % 360 - 180);
    m_flip->setChecked(m_canvas->isMirrored());
}

WP_REGISTER_PANEL({ "navigator", QT_TRANSLATE_NOOP("wp::Panels", "Navigator"),
    Qt::RightDockWidgetArea, true, 5, "right-nav", // Stacked above the other right panels
    [](const AppContext &ctx, QWidget *parent) -> QWidget * {
        return new NavigatorPanel(ctx, parent);
    } })

} // namespace wp
