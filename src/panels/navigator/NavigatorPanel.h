#pragma once

#include "panels/PanelRegistry.h"

#include <QFutureWatcher>
#include <QImage>
#include <QPointer>
#include <QPolygonF>
#include <QRectF>
#include <QTimer>
#include <QTransform>
#include <QWidget>

class QCheckBox;
class QDoubleSpinBox;
class QSlider;
class QSpinBox;
class QToolButton;

namespace wp {

class CanvasView;
class Document;

namespace navigator {

    // Maps the stage rectangle onto the thumbnail rectangle.
    QTransform stageToThumb(const QRectF &stageRect, const QRectF &thumbRect);
    // The visible part of the canvas as a polygon in thumbnail coordinates.
    // `viewToStage` is CanvasView::viewToStage().
    QPolygonF viewPolygon(
        const QTransform &viewToStage, const QSizeF &viewSize, const QTransform &stageToThumb);
    // How far to pan the canvas (view pixels, for CanvasView::panBy) so the
    // stage point ends up at the centre of the view.
    QPointF panDeltaToCentre(
        const QTransform &stageToView, const QSizeF &viewSize, const QPointF &stagePoint);
    // Zoom slider scale: logarithmic 2 % .. 6400 %.
    double zoomToPosition(double zoom);
    double positionToZoom(double position);
    constexpr int kZoomSteps = 1000;

} // namespace navigator

// Thumbnail of the current frame with the visible canvas area outlined; click
// or drag to pan there. Below it: zoom, rotation and flip controls.
class NavigatorPanel : public QWidget {
    Q_OBJECT

public:
    explicit NavigatorPanel(const AppContext &ctx, QWidget *parent = nullptr);

    // For tests.
    QRectF thumbRect() const;
    QPolygonF viewOutline() const; // In widget coordinates of the thumbnail area
    void refreshNow() { renderThumbnail(); }
    const QImage &thumbnail() const { return m_image; }
    QSpinBox *zoomField() const { return m_zoomField; }
    QSlider *zoomSlider() const { return m_zoomSlider; }
    QSlider *rotationSlider() const { return m_rotSlider; }
    QToolButton *flipButton() const { return m_flip; }
    void panToThumbPoint(const QPointF &p);

protected:
    void showEvent(QShowEvent *event) override;

private:
    class Thumb;
    void scheduleRender();
    void renderThumbnail();
    void renderInBackground();
    double renderScale() const;
    void showImage(QImage image);
    void syncControls();
    QRectF stageRect() const; // The thumbnail's source rectangle (output pixel space)
    QTransform stageToOutput() const;

    QPointer<CanvasView> m_canvas;
    Document *m_doc = nullptr;
    Thumb *m_thumb = nullptr;
    QImage m_image;
    QCheckBox *m_valueCheck = nullptr;
    bool m_dirty = true;
    QTimer m_debounce;
    QFutureWatcher<QImage> m_render;
    QSlider *m_zoomSlider = nullptr;
    QSpinBox *m_zoomField = nullptr;
    QSlider *m_rotSlider = nullptr;
    QSpinBox *m_rotField = nullptr;
    QToolButton *m_flip = nullptr;
    bool m_syncing = false;
};

} // namespace wp
