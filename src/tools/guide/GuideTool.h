#pragma once

#include "tools/Tool.h"

namespace wp {

// Drags the handles of the enabled, unlocked guides on the canvas (origin,
// vanishing points). Shift+drag on a ruler/grid/symmetry guide rotates it
// around its origin.
class GuideTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("guide"); }
    QString name() const override { return tr("Guide"); }
    Category category() const override { return Category::Utilities; }
    int order() const override { return 50; }
    QString description() const override
    {
        return tr("Drag guide handles to move them. Shift+drag rotates a ruler around its origin.");
    }
    QCursor cursor() const override { return Qt::ArrowCursor; }

    void press(const ToolEvent &e) override;
    void move(const ToolEvent &e) override;
    void release(const ToolEvent &e) override;
    void hover(const ToolEvent &e) override;
    void cancel() override;
    void paintOverlay(QPainter &p, const CanvasView &view) override;

    bool isDragging() const { return m_uid != 0; }

private:
    struct Hit {
        Uid uid = 0;
        int handle = -1; // -1: on the ruler line (rotate only)
    };
    Hit hitTest(const QPointF &stagePos, bool rotating) const;
    double hitRadiusStage() const;
    void apply(const QPointF &stagePos);

    Uid m_uid = 0;
    int m_handle = -1;
    bool m_rotate = false;
    QPointF m_grabOffset; // Handle position minus pointer position at press
    int m_dragCounter = 0;
    QString m_mergeKey;
    Hit m_hover;
};

} // namespace wp
