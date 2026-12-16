#pragma once

#include "tools/Tool.h"
#include "tools/inkpaint/PaintOps.h"

#include <QPolygonF>

#include <functional>

namespace wp {

// Shared state of the four paint tools: the Close Gap amount and the options
// are common, so switching between Paint / Paint Unpainted / Repaint / Unpaint
// keeps them.
struct PaintSettings {
    int gapIndex = 1; // 0 None, 1 Small, 2 Medium, 3 Large, 4 Custom
    double customGap = 8.0; // View pixels
    bool allDrawings = false;
    int tolerance = 24;

    double gapPixels() const;
};

// Paint, Paint Unpainted, Repaint and Unpaint: one implementation with a mode.
// Click fills/recolours/removes the zone under the cursor; dragging draws a
// lasso that processes every closed zone inside it.
class PaintTool : public Tool {
    Q_OBJECT

public:
    using Mode = paintops::PaintMode;

    explicit PaintTool(Mode mode, QObject *parent = nullptr);

    QString id() const override;
    QString name() const override;
    Category category() const override { return Category::InkPaint; }
    int order() const override;
    QKeySequence defaultShortcut() const override;
    QString description() const override;
    QCursor cursor() const override { return Qt::PointingHandCursor; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;
    QWidget *createOptionsBar(QWidget *parent) override;
    void saveSettings(QSettings &s) const override;
    void loadSettings(QSettings &s) override;

    // Shared by the four paint tools.
    static PaintSettings &settings();
    Mode mode() const { return m_mode; }

    // Applies the tool at a point (drawing coordinates are derived from `stage`).
    // Public so tests and scripts can drive it without a canvas.
    bool applyAt(const QPointF &stage);
    bool applyLasso(const QVector<QPointF> &stagePoints);

private:
    paintops::Params params(double stageScale) const;
    double viewScale() const;
    // op(drawing, current art layer, its mode, stage->local, stage units per drawing unit)
    using Op = std::function<paintops::Result(
        Drawing &, ArtLayer, ArtMode, const QTransform &, double)>;
    bool apply(const Op &op, const QString &text);
    ArtContent &targetArt(Drawing &d, ArtLayer art) const;

    Mode m_mode;
    QVector<QPointF> m_lasso; // Stage points
    QPointF m_pressView;
    double m_dragLength = 0;
    QPointF m_lastView;
    bool m_active = false;
    QPointF m_pressStage;
};

class PaintToolPaint : public PaintTool {
    Q_OBJECT
public:
    PaintToolPaint()
        : PaintTool(Mode::Paint)
    {
    }
};
class PaintToolUnpainted : public PaintTool {
    Q_OBJECT
public:
    PaintToolUnpainted()
        : PaintTool(Mode::PaintUnpainted)
    {
    }
};
class PaintToolRepaint : public PaintTool {
    Q_OBJECT
public:
    PaintToolRepaint()
        : PaintTool(Mode::Repaint)
    {
    }
};
class PaintToolUnpaint : public PaintTool {
    Q_OBJECT
public:
    PaintToolUnpaint()
        : PaintTool(Mode::Unpaint)
    {
    }
};

} // namespace wp
