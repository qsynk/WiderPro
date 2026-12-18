#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"
#include "tools/select/BoxGizmo.h"
#include "tools/select/SelectionSupport.h"

#include <QPainterPath>
#include <QPolygonF>

#include <set>
#include <utility>

namespace wp {

class SelectTool;

// ---------------------------------------------------------------------------
// Contour Editor: edit the points of strokes (and fill outlines).
class ContourEditorTool : public Tool {
    Q_OBJECT

public:
    using PointRef = std::pair<Uid, int>; // stroke uid + point index (fill: path element index)

    QString id() const override { return QStringLiteral("contour-editor"); }
    QString name() const override { return tr("Contour Editor"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+Q")); }
    QString description() const override
    {
        return tr("Edit stroke points. Click or marquee to select, drag to move, Delete removes, "
                  "Ctrl+click on a stroke adds a point.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    bool handleEditAction(EditAction action) override;
    QWidget *createOptionsWidget(QWidget *parent) override;

    int selectedPointCount() const { return int(m_points.size()); }
    const std::set<PointRef> &selectedPoints() const { return m_points; }
    void clearPointSelection();
    void selectPointsInArea(const QPainterPath &stageArea, bool add = false);
    void selectAllPoints();
    bool deleteSelectedPoints();
    // Inserts a point on the stroke nearest to `stagePos` (within tolerance).
    bool insertPointAt(const QPointF &stagePos, double stageTolerance = 4.0);

private:
    enum class Mode {
        Idle,
        Marquee,
        Drag,
    };
    struct Hit {
        Uid uid = 0;
        int index = -1;
        bool fill = false;
    };

    QTransform localToStage() const;
    Hit pointAt(const QPointF &viewPos) const;
    Uid strokeAt(const QPointF &stagePos, double stageTol, bool *fill) const;
    bool isVisibleStroke(const VectorStroke &s) const;
    void applyDrag(const QPointF &stageNow);

    std::set<PointRef> m_points;
    QList<QMetaObject::Connection> m_contextLinks;
    QSet<Uid> m_active; // Strokes/fills whose points are shown
    Uid m_hover = 0;
    Mode m_mode = Mode::Idle;
    QPointF m_pressStage;
    QPointF m_pressView;
    QPointF m_endStage;
    Qt::KeyboardModifiers m_mods;
    bool m_moved = false;
    DrawingEdit m_edit;
    Drawing m_orig;
};

// ---------------------------------------------------------------------------
// Smooth Editor: brush over strokes to smooth and simplify them.
class SmoothEditorTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        double size = 60.0; // Brush diameter, stage units
        double smoothness = 0.6; // 0..1
        bool pinch = false;
    };

    QString id() const override { return QStringLiteral("smooth-editor"); }
    QString name() const override { return tr("Smooth Editor"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override
    {
        return QKeySequence(QStringLiteral("Alt+Shift+S"));
    }
    QString description() const override
    {
        return tr("Smooth strokes or pinch a single vector line by dragging it.");
    }
    double brushCursorSize() const override { return m_settings.size; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }

private:
    bool smoothAt(const QPointF &stagePos);
    bool beginPinch();
    int m_pinchIndex = -1;
    QVector<StrokePoint> m_original, m_samples;
    QVector<double> m_weights;

    Settings m_settings;
    DrawingEdit m_edit;
    bool m_active = false;
    bool m_changed = false;
    QPointF m_last;
};

// ---------------------------------------------------------------------------
// Perspective: four-corner cage around the selection (or the whole art layer).
class PerspectiveTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("perspective"); }
    QString name() const override { return tr("Perspective"); }
    Category category() const override { return Category::Selection; }
    int order() const override { return 40; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+0")); }
    QString description() const override
    {
        return tr("Drag the corners of the cage to apply a perspective distortion.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void activate() override;
    void deactivate() override;
    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;

    // Overrides where the selection comes from (default: the Select tool).
    void setSelectionSource(const SelectTool *select) { m_source = select; }
    const QPolygonF &cage() const { return m_quad; }
    void refreshCage();

private:
    QTransform localToStage() const;
    const sel::ItemSet *selectedItems() const;
    int cornerAt(const QPointF &viewPos) const;
    void applyCage();

    const SelectTool *m_source = nullptr;
    QPolygonF m_quad; // Current cage (stage)
    QPolygonF m_origQuad; // Cage at drag start
    int m_corner = -1;
    DrawingEdit m_edit;
    Drawing m_orig;
    sel::ItemSet m_items; // Items the cage acts on (empty set + m_wholeLayer = everything)
    bool m_wholeLayer = true;
    bool m_dragging = false;
    bool m_moved = false;
    bool m_ownChange = false;
    bool m_connected = false;
};

// ---------------------------------------------------------------------------
// Cutter: cut art inside a lasso out of the current art layer.
class CutterTool : public Tool {
    Q_OBJECT

public:
    struct Settings {
        bool keepInside = false;
    };

    QString id() const override { return QStringLiteral("cutter"); }
    QString name() const override { return tr("Cutter"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+T")); }
    QString description() const override
    {
        return tr("Cut art inside a lasso out of the layer and copy it to the clipboard "
                  "(hold Alt for a rectangle).");
    }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    Settings &settings() { return m_settings; }
    // Cuts the art under `stageArea`; returns false if nothing changed.
    bool cutArea(const QPainterPath &stageArea);

private:
    QPainterPath currentShape() const;

    Settings m_settings;
    bool m_active = false;
    bool m_rect = false;
    QPolygonF m_lasso;
    QPointF m_start;
    QPointF m_end;
};

// ---------------------------------------------------------------------------
// Drawing Pivot: sets the embedded pivot of the current drawing.
class DrawingPivotTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("drawing-pivot"); }
    QString name() const override { return tr("Drawing Pivot"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 40; }
    QKeySequence defaultShortcut() const override
    {
        return QKeySequence(QStringLiteral("Shift+P"));
    }
    QString description() const override
    {
        return tr("Click or drag to set the pivot point stored with the current drawing.");
    }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;

private:
    void setPivotFromStage(const QPointF &stage);

    DrawingEdit m_edit;
    bool m_active = false;
    bool m_changed = false;
};

// ---------------------------------------------------------------------------
// Rotate View: rotates the canvas view.
class RotateViewTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("rotate-view"); }
    QString name() const override { return tr("Rotate View"); }
    Category category() const override { return Category::Navigation; }
    int order() const override { return 30; }
    QKeySequence defaultShortcut() const override
    {
        return QKeySequence(QStringLiteral("Ctrl+Alt+R"));
    }
    QString description() const override
    {
        return tr("Drag to rotate the view (Shift snaps to 15 degrees). Double-click to reset.");
    }
    QCursor cursor() const override { return Qt::SizeAllCursor; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    void cancel() override;
    QWidget *createOptionsWidget(QWidget *parent) override;

private:
    double angleOf(const QPointF &viewPos) const;

    bool m_active = false;
    double m_startAngle = 0;
    double m_startRotation = 0;
};

} // namespace wp
