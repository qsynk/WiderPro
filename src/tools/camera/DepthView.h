#pragma once

#include "core/Types.h"

#include <QPointer>
#include <QVector>
#include <QWidget>

namespace wp {

class Document;
class Layer;

// The layers seen from the side: near at the left, far at the right. Dragging
// a layer's mark moves it in depth, so that the camera passes it more slowly
// or more quickly than the others.
class DepthView : public QWidget {
    Q_OBJECT

public:
    explicit DepthView(Document *doc, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QPointF markOf(int row) const; // Where a layer's mark is
    double depthAt(double x) const;
    double xOf(double depth) const;

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
    QVector<Layer *> rows() const; // Top level, front to back
    int rowHeight() const;
    QRectF track() const; // Where the marks run
    void setDepth(Uid layer, double depth);

    QPointer<Document> m_doc;
    Uid m_drag = 0;
    int m_gesture = 0;
};

} // namespace wp
