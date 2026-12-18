#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

#include <QVector>

#include <memory>

namespace wp {

class Scene;

struct ShapeSettings {
    double width = 3.0; // Stage units
    int cap = 0; // 0 round, 1 flat, 2 square
    int join = 0; // 0 round, 1 miter, 2 bevel
    int style = 0; // 0 pencil line, 1 invisible stroke
    bool autoFill = false;
    bool drawBehind = false;
};

// What a shape tool produced, in stage coordinates.
struct ShapeGeometry {
    QVector<QPointF> points;
    bool closed = false;
    bool smooth = false;
};

// Shared behaviour of Line, Rectangle, Ellipse and Polyline: options, preview
// readout, and turning the finished geometry into strokes / fills / pixels.
class ShapeTool : public Tool {
    Q_OBJECT

public:
    Category category() const override { return Category::Shapes; }
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // Shared between the shape tools so a width change carries over.
    static ShapeSettings &settings();

    // Adds the geometry to the current drawing as one undo step.
    bool commitShape(const ShapeGeometry &shape);

protected:
    bool drawShape(Document *doc, const ShapeGeometry &shape);
    virtual bool supportsFill() const { return true; }
    // Paints a preview of the shape and a readout label (view coordinates).
    void paintShapePreview(QPainter &p, const CanvasView &view, const ShapeGeometry &shape,
        const QPointF &anchorStage, const QString &readout) const;
    double viewScale() const;
    QPointF snapped(const QPointF &stage) const;
};

// Tools that create a shape by dragging from one corner to the opposite one.
class DragShapeTool : public ShapeTool {
    Q_OBJECT

public:
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;

    const Scene *liquidPreview() const;
    // The geometry for a drag from `a` to `b` (stage). Public for tests.
    virtual ShapeGeometry build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const
        = 0;

protected:
    virtual QString readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const = 0;

private:
    std::unique_ptr<Document> m_preview;
    bool m_previewReady = false;
    bool m_active = false;
    QPointF m_start, m_end;
    Qt::KeyboardModifiers m_mods;
};

class LineTool : public DragShapeTool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("line"); }
    QString name() const override { return tr("Line"); }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+\\")); }
    QString description() const override
    {
        return tr("Draw a straight line. Shift snaps to 15 degrees.");
    }
    ShapeGeometry build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;

protected:
    bool supportsFill() const override { return false; }
    QString readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;
};

class RectangleTool : public DragShapeTool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("rectangle"); }
    QString name() const override { return tr("Rectangle"); }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+7")); }
    QString description() const override
    {
        return tr("Draw a rectangle. Shift for a square, Alt to draw from the centre.");
    }
    ShapeGeometry build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;

protected:
    QString readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;
};

class EllipseTool : public DragShapeTool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("ellipse"); }
    QString name() const override { return tr("Ellipse"); }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+=")); }
    QString description() const override
    {
        return tr("Draw an ellipse. Shift for a circle, Alt to draw from the centre.");
    }
    ShapeGeometry build(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;

protected:
    QString readout(const QPointF &a, const QPointF &b, Qt::KeyboardModifiers m) const override;
};

// Click for corner points, click-drag for smooth curve points. Double-click or
// Enter finishes, Esc cancels, clicking the first point closes the shape.
class PolylineTool : public ShapeTool {
    Q_OBJECT

public:
    struct Node {
        QPointF pos;
        QPointF out; // Handle offsets (stage units); zero = corner
        QPointF in;
    };

    QString id() const override { return QStringLiteral("polyline"); }
    QString name() const override { return tr("Polyline"); }
    int order() const override { return 40; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+-")); }
    QString description() const override
    {
        return tr("Click for corners, drag for curves. Double-click or Enter to finish, "
                  "Esc to cancel, click the first point to close.");
    }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;

    const QVector<Node> &nodes() const { return m_nodes; }
    // Builds the dense point list of the nodes so far.
    static ShapeGeometry buildGeometry(const QVector<Node> &nodes, bool closed);
    bool finish(bool closed = false);

private:
    QVector<Node> m_nodes;
    QPointF m_hover;
    QPointF m_pressStage, m_pressView;
    bool m_pressed = false;
    bool m_dragging = false;
};

} // namespace wp
