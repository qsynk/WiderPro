#pragma once

#include "core/Types.h"

#include <QColor>
#include <QString>

namespace wp {
class Document;

// What the cards "Take over Colours", "Propose Shade" and "Colour to
// Transparent" do to the painted art of the current drawing.
struct ColourJob {
    enum class Operation { Match, Shade, Remove };
    Operation op = Operation::Remove;
    QString file; // Match: the picture whose colours are taken over
    double strength = .75;
    bool palette = false, skin = false, lines = true, above = true; // above: on a new layer
    int angle = -45, steps = 2; // Shade: where the light comes from, and how many tones
    bool soft = false;
    QColor colour = Qt::white; // Remove: the colour that becomes clear
};

// Without the card, in one undo step. Returns what is wrong, or nothing.
QString applyColourJob(Document &doc, const ColourJob &job);

} // namespace wp
