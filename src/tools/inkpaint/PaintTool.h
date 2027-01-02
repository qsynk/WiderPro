#pragma once

#include "tools/Tool.h"
#include "tools/inkpaint/FillOps.h"
#include "tools/inkpaint/FillPreview.h"
#include "tools/inkpaint/PaintOps.h"

#include <QPolygonF>
#include <QTimer>

#include <functional>
#include <memory>

namespace wp {

// Shared state of the four paint tools: the Close Gap amount and the options
// are common, so switching between Paint / Paint Unpainted / Repaint / Unpaint
// keeps them.
struct PaintSettings {
    int gapIndex = 1; // 0 None, 1 Small, 2 Medium, 3 Large, 4 Custom
    double customGap = 8.0; // View pixels
    bool allDrawings = false; // Same as applyTo == AllDrawings (kept for saved settings and scripts)
    int tolerance = 24;
    bool darkest = false;
    int extent = 0; // Connected, similar or exterior
    int referTo = 0; // selops::Refer: 0 Editing layer, 1 All visible layers, 2 Reference layers
    int areaScale = 0; // Px; grows (+) or shrinks (-) the fill under / away from the lines
    int narrow = 0; // Also fill gaps narrower than this many px (bitmap); 0 = off
    int applyTo = 0; // fillops::ApplyTo: current drawing, cell selection range, all drawings
    bool onionSkinColour = false; // Pick fill colour from active onion skins at click point (G141)

    int drag = 0; // What dragging does: 0 areas inside, 1 the drawn shape, 2 polygon (clicks)
    bool preview = true; // Show what a click would fill

    double gapPixels() const;
    fillops::ApplyTo effectiveApplyTo() const
    {
        return allDrawings ? fillops::ApplyTo::AllDrawings : fillops::ApplyTo(applyTo);
    }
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
    void hover(const ToolEvent &e) override;
    void doubleClick(const ToolEvent &e) override;
    bool keyPress(QKeyEvent *e) override;
    bool wantsKey(const QKeyEvent *e) const override;
    void deactivate() override;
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
    // Run on the calling thread and return whether anything changed.
    bool applyAt(const QPointF &stage);
    bool applyLasso(const QVector<QPointF> &stagePoints);
    // The same on a worker thread: the call returns at once and the result is
    // applied on the GUI thread as one undo step. A click while a fill runs
    // waits its turn (see fillops::AsyncQueue). True when the fill was queued.
    bool applyAtAsync(const QPointF &stage);
    bool applyLassoAsync(const QVector<QPointF> &stagePoints);
    // Fills the drawn outline itself, whatever lines are under it.
    bool applyShape(const QVector<QPointF> &stagePoints, bool async = false);
    // Every closed area of the drawing that has no colour yet.
    bool fillAllAreas(bool async = false);
    const FillPreview &preview() const { return m_preview; }
    static bool fillBusy() { return fillops::AsyncQueue::instance().busy(); }

private:
    void finishPolygon();
    FillPreview m_preview;
    QVector<QPointF> m_polygon; // Corners clicked so far
    QPointF m_hover;
    fillops::FillSettings fillSettings() const;
    double viewScale() const;
    using Op = fillops::ItemOp;
    // Builds the job on the GUI thread; the returned work runs anywhere.
    fillops::AsyncQueue::Work prepareWork(const Op &op, std::shared_ptr<bool> ok);
    fillops::AsyncQueue::Work prepareOnionPickWork(const QPointF &stage, std::shared_ptr<bool> ok);
    bool run(const Op &op, bool async);
    bool runOnionPick(const QPointF &stage, bool async);
    void changed();
    QTimer m_notify;

    Mode m_mode;
    QVector<QPointF> m_lasso; // Stage points
    int m_startTolerance = 0;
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
