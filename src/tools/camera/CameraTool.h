#pragma once

#include "core/Scene.h"
#include "tools/Tool.h"

#include <QElapsedTimer>
#include <QPolygonF>
#include <QVector>

class QMenu;

namespace wp {

class Layer;

// The camera held in the hand: its frame on the stage to move, zoom and turn,
// and its path with the keys as points.
class CameraTool : public Tool {
    Q_OBJECT

public:
    enum class Part { None, Inside, Corner, Turn, Key, Point, Pick };
    struct Hit {
        Part part = Part::None;
        int frame = 0; // Of a key or a followed point
    };

    CameraTool() = default;

    QString id() const override { return QStringLiteral("camera"); }
    QString name() const override { return tr("Camera"); }
    Category category() const override { return Category::Animation; }
    int order() const override { return 5; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Shift+C")); }
    QString description() const override
    {
        return tr("Drag inside the frame to move the camera, a corner to zoom, the round handle "
                  "to turn it. The wheel zooms.");
    }
    QCursor cursor() const override { return m_cursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void cancel() override;
    bool wheel(const ToolEvent &e, double steps) override;
    bool wantsKey(const QKeyEvent *e) const override;
    bool keyPress(QKeyEvent *e) override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;

    // What lies under a point of the canvas, and where the handles are (view).
    Hit hitTest(const QPointF &viewPos) const;
    QPolygonF frameInView() const; // Top left, top right, bottom right, bottom left
    QPointF turnHandle() const;
    QPointF keyInView(int frame) const;
    // While picking, a click marks what to follow on this frame and a drag
    // boxes it for tracking.
    void setPicking(bool on);
    bool isPicking() const { return m_picking; }
    // "Fit background to camera path": draws how large the picture of the
    // current layer has to be so that no edge is ever seen.
    void setShowNeeded(bool on);
    bool showsNeeded() const { return m_showNeeded; }
    // That area, in the drawing's place on the stage (before depth).
    QRectF neededArea() const;
    const Layer *neededFor() const; // Whose picture that is
    // The menu for the camera key at `frame` (also used by tests).
    QMenu *keyMenu(int frame, QWidget *parent);

signals:
    void pickingChanged(bool on);

private:
    int activeCamera() const;
    void begin(const Hit &hit, const ToolEvent &e);
    void apply(const ToolEvent &e);
    void refreshPath(int camera) const;

    void pick(const QPointF &from, const QPointF &to);

    bool m_picking = false;
    bool m_showNeeded = false;
    mutable QRectF m_needed;
    mutable quint64 m_neededRevision = ~quint64(0);
    mutable Uid m_neededLayer = 0;
    QPointF m_pickTo; // Stage
    Hit m_drag;
    bool m_changed = false;
    CameraState m_start;
    int m_frame = 0;
    int m_camera = 0;
    QPointF m_press; // Stage
    QPointF m_centre; // Of the frame at the start, stage
    int m_gesture = 0;
    int m_wheel = 0;
    QElapsedTimer m_wheelClock;
    QCursor m_cursor = Qt::ArrowCursor;
    mutable quint64 m_pathRevision = ~quint64(0);
    mutable int m_pathCamera = -1;
    mutable QVector<QPointF> m_path; // Where the camera looks, per frame, stage
};

} // namespace wp
