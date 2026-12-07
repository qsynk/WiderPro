// Hand and Zoom tools. (Space+drag pans and Ctrl+Space+drag zooms with any tool.)

#include "canvas/CanvasView.h"
#include "tools/Tool.h"
#include "tools/ToolRegistry.h"

#include <QPainter>

#include <cmath>

namespace wp {

class HandTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("hand"); }
    QString name() const override { return tr("Hand"); }
    Category category() const override { return Category::Navigation; }
    int order() const override { return 10; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("H")); }
    QString description() const override
    {
        return tr("Drag to pan the view. Hold Space to pan with any tool.");
    }
    QCursor cursor() const override { return Qt::OpenHandCursor; }

    void press(const ToolEvent &e) override
    {
        m_start = e.viewPos;
        m_last = e.viewPos;
        m_down = true;
        canvas()->setCursor(Qt::ClosedHandCursor);
    }
    void move(const ToolEvent &e) override
    {
        if (!m_down)
            return;
        canvas()->panBy(e.viewPos - m_last);
        m_last = e.viewPos;
    }
    void release(const ToolEvent &) override
    {
        m_down = false;
        canvas()->setCursor(cursor());
    }

private:
    QPointF m_start;
    QPointF m_last;
    bool m_down = false;
};

class ZoomTool : public Tool {
    Q_OBJECT

public:
    QString id() const override { return QStringLiteral("zoom"); }
    QString name() const override { return tr("Zoom"); }
    Category category() const override { return Category::Navigation; }
    int order() const override { return 20; }
    QKeySequence defaultShortcut() const override { return QKeySequence(QStringLiteral("Alt+Z")); }
    QString description() const override
    {
        return tr("Click to zoom in, Alt+click to zoom out, drag a rectangle to zoom to it.");
    }

    void press(const ToolEvent &e) override
    {
        m_start = e.viewPos;
        m_current = e.viewPos;
        m_down = true;
    }
    void move(const ToolEvent &e) override
    {
        if (!m_down)
            return;
        m_current = e.viewPos;
        requestRepaint();
    }
    void release(const ToolEvent &e) override
    {
        if (!m_down)
            return;
        m_down = false;
        const QRectF r = QRectF(m_start, e.viewPos).normalized();
        if (r.width() > 8 && r.height() > 8) {
            canvas()->fitStageRect(canvas()->viewToStage().mapRect(r));
        } else {
            const double factor
                = (e.modifiers & Qt::AltModifier) || e.button == Qt::RightButton ? 1 / 1.5 : 1.5;
            canvas()->setZoomAt(canvas()->zoom() * factor, e.viewPos);
        }
        requestRepaint();
    }
    void cancel() override
    {
        m_down = false;
        requestRepaint();
    }
    void paintOverlay(QPainter &p, const CanvasView &) override
    {
        if (!m_down)
            return;
        p.setPen(QPen(QColor(61, 139, 255), 1, Qt::DashLine));
        p.setBrush(QColor(61, 139, 255, 30));
        p.drawRect(QRectF(m_start, m_current).normalized());
    }

private:
    QPointF m_start;
    QPointF m_current;
    bool m_down = false;
};

WP_REGISTER_TOOL(HandTool)
WP_REGISTER_TOOL(ZoomTool)

} // namespace wp

#include "NavigationTools.moc"
