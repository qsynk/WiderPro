#pragma once

#include "tools/Tool.h"
#include "tools/ToolSupport.h"

namespace wp {

// Drag a short line across a gap: both ends snap to the nearest stroke
// end points (or points) and an invisible straight stroke closes the gap so
// the paint tools see a closed zone.
class CloseGapTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("close-gap"); }
    QString name() const override { return tr("Close Gap"); }
    Category category() const override { return Category::InkPaint; }
    int order() const override { return 50; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+C")); }
    QString description() const override
    {
        return tr("Drag across a gap in the line art to close it with an invisible stroke.");
    }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;
    QWidget *createOptionsWidget(QWidget *parent) override;

    // Adds the invisible stroke between two stage points. Returns false (with a
    // message) when it could not be added. Public for tests/scripts.
    bool closeGap(const QPointF &fromStage, const QPointF &toStage);

    // Snapped position (stage) of a point: nearest stroke end point, then any
    // stroke point within 12 view pixels.
    QPointF snapStage(const QPointF &stage) const;

private:
    QPointF m_start, m_end;
    bool m_active = false;
};

} // namespace wp
