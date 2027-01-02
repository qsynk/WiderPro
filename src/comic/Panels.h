#pragma once

#include "core/Layer.h"

#include <QPolygonF>

#include <optional>

namespace wp {

class Document;

namespace comic {

    // The frame of a panel. A panel is a folder that holds a "Border" layer
    // and the layers that are drawn inside it; the folder's mask follows the
    // frame. Both are made again from this whenever it changes.
    struct Frame {
        QPolygonF corners; // Clockwise on screen, without the first point again
        double line = 8; // Width of the border; 0 = no line
        double round = 0; // Radius of the corners
        double hand = 0; // 0..1: how unsteady the line looks
        int seed = 1;
        QColor colour = Qt::black;

        static Frame rect(const QRectF &box);
        QJsonObject toJson() const;
        static std::optional<Frame> fromJson(const QJsonObject &o);
        QRectF bounds() const { return corners.boundingRect(); }
        bool contains(const QPointF &p) const { return corners.containsPoint(p, Qt::OddEvenFill); }
    };

    struct Gaps {
        double across = 16; // Between panels side by side
        double down = 24; // Between panels one above the other
        // The gap for a cut along `direction`.
        double along(const QPointF &direction) const;
    };

    // --- Geometry ----------------------------------------------------------
    double area(const QPolygonF &p);
    // Clockwise, without doubled points or points on a straight side.
    QPolygonF tidy(const QPolygonF &p);
    // The two halves of a frame cut along the line through a and b, the upper
    // (or left) one first. Empty when the line does not divide it.
    QVector<Frame> split(const Frame &frame, const QPointF &a, const QPointF &b, const Gaps &gaps);
    // One frame around both.
    Frame joined(const Frame &a, const Frame &b);
    // Whether the segment a-b enters and leaves the frame.
    bool crosses(const Frame &frame, const QPointF &a, const QPointF &b);
    // Side `edge` (from corner `edge` to the next) of frames[which], moved
    // outwards by `by`. The frames across the gap move with it.
    QVector<Frame> moveEdge(const QVector<Frame> &frames, int which, int edge, double by, double reach);
    // Corner `corner` of frames[which] taken to `to`, with the corners that
    // meet it across a gap.
    QVector<Frame> moveCorner(const QVector<Frame> &frames, int which, int corner, const QPointF &to, double reach);
    // The middle of the border line, or with no line the edge of the panel.
    QPolygonF outline(const Frame &frame);

    // --- In the document ---------------------------------------------------
    struct Panel {
        Uid layer = 0; // The folder
        Frame frame;
    };
    QVector<Panel> panels(const Document &doc);
    std::optional<Frame> frameOf(const Layer &layer);
    // The folder a layer belongs to, if it is a panel or inside one.
    Uid panelAround(const Document &doc, Uid layer);
    // The panel under a point, the front one first.
    Uid panelAt(const Document &doc, const QPointF &stage);
    // A new panel with an empty layer to draw on, which becomes the current one.
    // Returns the folder.
    Uid addPanel(Document &doc, const Frame &frame);
    // The layer of a panel that is drawn on (not the border).
    Uid drawingLayerOf(const Document &doc, Uid panel);
    void setFrame(Document &doc, Uid panel, const Frame &frame, const QString &text);
    void setFrames(Document &doc, const QVector<Panel> &changed, const QString &text);
    // Cuts one panel in two and returns the new one (0: the line misses it).
    // What is drawn stays in the first half.
    Uid cut(Document &doc, Uid panel, const QPointF &a, const QPointF &b, const Gaps &gaps);
    // Every panel the drawn line goes right through; if it goes through none,
    // the one it was drawn in. Returns the new panels.
    QVector<Uid> cutAlong(Document &doc, const QPointF &a, const QPointF &b, const Gaps &gaps);
    // Moves what is in `other` into `panel` and gives it a frame around both.
    bool join(Document &doc, Uid panel, Uid other);

    // --- Ready layouts -----------------------------------------------------
    struct Layout {
        QString id, name;
        bool strip = false; // Made for a long strip
    };
    QVector<Layout> layouts();
    // The frames of a layout on a page, in reading order.
    QVector<Frame> layoutFrames(const QString &id, const QRectF &page, const Gaps &gaps, const Frame &look);
    // Adds them all as one step. Returns the folders.
    QVector<Uid> applyLayout(Document &doc, const QString &id, const QRectF &page, const Gaps &gaps, const Frame &look);

} // namespace comic
} // namespace wp
