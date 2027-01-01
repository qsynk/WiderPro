#pragma once

#include <QImage>
#include <QPointer>
#include <QTimer>
#include <QWidget>

namespace wp {

class CanvasView;
class Document;

// "Camera view": a small picture of what the camera sees, in a corner of the
// canvas while one draws.
class CameraInset : public QWidget {
    Q_OBJECT

public:
    CameraInset(CanvasView *canvas, Document *doc);

    static CameraInset *of(const CanvasView *canvas);
    static void toggle(CanvasView *canvas);
    const QImage &picture() const { return m_picture; }
    void refresh(); // Renders now

protected:
    void paintEvent(QPaintEvent *) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void later();
    void place();

    CanvasView *m_canvas;
    QPointer<Document> m_doc;
    QImage m_picture;
    QString m_label;
    bool m_edge = false;
    QTimer m_timer;
};

} // namespace wp
