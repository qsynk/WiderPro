#pragma once

#include "core/Types.h"
#include "geom/ShapeInbetween.h"

#include <QString>
#include <QVector>

namespace wp {

class Document;
class Layer;

namespace inbetween {

    // The two key drawings around a frame of a drawing layer: the drawing there
    // and the next one that is no in-between.
    struct Keys {
        QString from, to;
        int start = -1; // The first frame of `from`
        int end = -1; // The first frame of `to`
        bool valid() const { return start >= 0 && end > start; }
    };
    Keys keysAt(const Layer &layer, int frame);

    struct Options {
        int step = 2; // On ones, twos, threes
        geom::Ease ease = geom::Ease::Even;
        QVector<geom::ShapePair> pairs; // Corrections
    };
    // How many drawings would be made (0: no room).
    int roomFor(const Keys &keys, int step);

    // Fills the frames between the keys with new drawings, marked as in-betweens;
    // earlier ones there are replaced. A chart with as many ticks sets the
    // spacing. One undo step. Returns the number made; else `error` says why.
    int make(Document &doc, Uid layer, int frame, const Options &options, QString *error = nullptr);

} // namespace inbetween

} // namespace wp
