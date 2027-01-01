#pragma once

#include <QImage>
#include <QPointF>
#include <QPointer>
#include <QWidget>

#include "core/Scene.h"

namespace wp {

class CanvasView;
class Document;

// "Look through the camera": lies over the canvas and shows the frame exactly
// as it is exported. Dragging, the wheel and turning move the camera itself,
// like holding one.
class LookThrough : public QWidget {
    Q_OBJECT

public:
    explicit LookThrough(CanvasView *canvas, Document *doc);

    static LookThrough *of(const CanvasView *canvas); // Null when not looking through
    static void toggle(CanvasView *canvas);

    QRectF pictureRect() const; // Where the frame is shown
    void pressAt(const QPointF &at, Qt::MouseButton button);
    void moveTo(const QPointF &at);
    void release();
    void zoomBy(double steps, const QPointF &at);
    void leave();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    bool event(QEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum class Drag { None, Move, Turn };

    // Stage units the camera moves when the picture is dragged by `view` pixels.
    QPointF stageBy(const QPointF &view) const;

    CanvasView *m_canvas;
    QPointer<Document> m_doc;
    Drag m_drag = Drag::None;
    QPointF m_press;
    CameraState m_start;
    int m_camera = 0;
    int m_frame = 0;
    int m_gesture = 0;
    QImage m_picture;
    quint64 m_pictureRevision = ~quint64(0);
    int m_pictureFrame = -1;
};

} // namespace wp
