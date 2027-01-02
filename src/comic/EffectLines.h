#pragma once

#include "core/Layer.h"

#include <QPainterPath>

#include <optional>

namespace wp {

class Document;

namespace comic {

    // Focus lines and speed lines as a description: what the tool and scripts
    // make strokes from, and what a layer keeps to stay adjustable.
    struct LineSettings {
        int count = 120;
        double length = 0.6; // 0..1 of the room there is
        double variation = 0.5; // 0..1
        double thickness = 8.0; // Stage units, at the widest
        double gap = 0.0; // Speed lines: clear middle of the band, 0..1
        unsigned seed = 1;
        double taper = 1.0; // 0 = even width, 1 = pointed ends
        int bundle = 1; // Lines that stay close together
        bool box = false; // Focus lines: a box stays clear, not an ellipse
        bool flash = false; // Focus lines: a solid burst
        bool rain = false; // Speed lines: short strokes scattered over the band
    };

    // Focus lines: centre and the radii of the clear middle. Speed lines: both
    // ends of the middle of the band, its half width and how far it bends.
    struct LinePlacement {
        QPointF a;
        QPointF b; // Focus: (radius x, radius y)
        double halfWidth = 0;
        double bend = 0; // Stage units the middle of the band is pushed aside
    };

    struct EffectLines {
        bool focus = true;
        LineSettings settings;
        LinePlacement place;
        ColorId colour = 0;

        QJsonObject toJson() const;
        static std::optional<EffectLines> fromJson(const QJsonObject &o);
    };

    // One line, from its outer (or first) end to the other.
    struct EffectLine {
        QPointF from;
        QPointF to;
        double width = 1.0; // Stage units, at the widest
        QPointF control; // Where a bent line is pulled to; else the middle
        bool bent = false;
        QPointF at(double t) const;
    };

    // `frame` is the camera's rectangle: focus lines come from beyond it.
    // A flash has no lines.
    QVector<EffectLine> effectLines(const EffectLines &e, const QRectF &frame);
    // How wide a line is along its length, 0..1.
    double linePressure(const EffectLines &e, double t);
    // The area one line covers (stage).
    QPainterPath linePath(const EffectLines &e, const EffectLine &line);
    // The solid burst (stage), odd-even filled.
    QPainterPath flashPath(const EffectLines &e, const QRectF &frame);
    // Everything as one list of areas (stage).
    QVector<QPainterPath> effectAreas(const EffectLines &e, const QRectF &frame);
    // The same as editable vector art in a drawing's coordinates.
    void addEffectArt(ArtContent &art, const EffectLines &e, const QRectF &frame, const QTransform &toLocal,
        double stagePerUnit);

    // --- Layers that stay adjustable ---------------------------------------
    std::optional<EffectLines> effectLinesOf(const Layer &layer);
    // A new vector layer above the current one with the lines on it.
    Uid addEffectLayer(Document &doc, const EffectLines &e);
    // Makes the layer's lines again.
    void setEffectLines(Document &doc, Uid layer, const EffectLines &e);
    // The lines stay, as ordinary lines.
    void releaseEffectLines(Document &doc, Uid layer);

} // namespace comic
} // namespace wp
