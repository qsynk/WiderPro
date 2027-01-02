#include "canvas/BrushCursor.h"

#include "app/CommandRegistry.h"
#include "app/Preferences.h"
#include "canvas/CanvasView.h"
#include "tools/ToolManager.h"

#include <QPainter>

#include <algorithm>

namespace wp::brushcursor {

namespace {
    const char *const kKey = "canvas/brushCursor";
    int cached = -1; // Read once: painting asks for it at every move
}

Shape shape()
{
    if (cached < 0)
        cached = std::clamp(
            Preferences::instance()->value(QString::fromLatin1(kKey), 0).toInt(), 0, 4);
    return Shape(cached);
}

void setShape(Shape s)
{
    cached = int(s);
    Preferences::instance()->setValue(QString::fromLatin1(kKey), cached);
}

QCursor pointer()
{
    const Shape s = shape();
    return s == Shape::OutlineCross || s == Shape::Cross ? QCursor(Qt::CrossCursor)
                                                         : QCursor(Qt::BlankCursor);
}

void paint(QPainter &p, const QPointF &at, double radius, double squash, double angle)
{
    const Shape s = shape();
    if (s == Shape::Cross)
        return;
    p.save();
    p.translate(at);
    p.rotate(-angle);
    // Dark outside light, so that it shows on any art.
    if (s != Shape::Dot) {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0, 0, 0, 160), 1));
        p.drawEllipse(QPointF(), radius + 0.5, radius * squash + 0.5);
        p.setPen(QPen(QColor(255, 255, 255, 200), 1));
        p.drawEllipse(QPointF(), radius - 0.5, std::max(0.5, radius * squash - 0.5));
    }
    if (s == Shape::Dot || s == Shape::OutlineDot) {
        p.setPen(QPen(QColor(255, 255, 255, 220), 1));
        p.setBrush(QColor(0, 0, 0, 230));
        p.drawEllipse(QPointF(), 2.0, 2.0);
    }
    p.restore();
}

} // namespace wp::brushcursor

namespace {

void choose(const wp::AppContext &c, wp::brushcursor::Shape shape)
{
    wp::brushcursor::setShape(shape);
    if (c.canvas) {
        const wp::Tool *t = c.tools ? c.tools->currentTool() : nullptr;
        if (t && t->brushCursorSize() > 0)
            c.canvas->setCursor(wp::brushcursor::pointer());
        c.canvas->update();
    }
}

bool chosen(wp::brushcursor::Shape shape)
{
    return wp::brushcursor::shape() == shape;
}

} // namespace

#define WP_CURSOR_COMMAND(id, text, order, value)                                                  \
    WP_REGISTER_COMMAND({ id, QT_TRANSLATE_NOOP("wp::Commands", text), "View/Brush Cursor", order, \
        {}, [](const wp::AppContext &c) { choose(c, value); }, {},                                 \
        [](const wp::AppContext &) { return chosen(value); } })

WP_CURSOR_COMMAND("view.cursorOutlineCross", "Outline and Cross", 343, wp::brushcursor::Shape::OutlineCross)
WP_CURSOR_COMMAND("view.cursorOutline", "Outline", 344, wp::brushcursor::Shape::Outline)
WP_CURSOR_COMMAND("view.cursorOutlineDot", "Outline and Dot", 345, wp::brushcursor::Shape::OutlineDot)
WP_CURSOR_COMMAND("view.cursorDot", "Dot", 346, wp::brushcursor::Shape::Dot)
WP_CURSOR_COMMAND("view.cursorCross", "Cross", 347, wp::brushcursor::Shape::Cross)
