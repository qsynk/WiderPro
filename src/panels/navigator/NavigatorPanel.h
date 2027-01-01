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

class QAbstractButton;

namespace wp {

class CanvasView;
class Document;

namespace kit {
    class IconButton;
    class SliderBar;
}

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
    kit::SliderBar *zoomBar() const { return m_zoomBar; }
    kit::SliderBar *rotationBar() const { return m_rotBar; }
    QAbstractButton *flipButton() const;
    // One zoom step in (positive) or out.
    void zoomBy(int steps);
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
    kit::IconButton *m_valueCheck = nullptr;
    bool m_dirty = true;
    QTimer m_debounce;
    QFutureWatcher<QImage> m_render;
    kit::SliderBar *m_zoomBar = nullptr;
    kit::SliderBar *m_rotBar = nullptr;
    kit::IconButton *m_flip = nullptr;
};

} // namespace wp
