#pragma once

#include "core/Types.h"

#include <QRectF>
#include <QString>
#include <QVector>

namespace wp {

class Document;
class Layer;

namespace comic {

    // --- Align and distribute ----------------------------------------------
    enum class Align { Left, Centre, Right, Top, Middle, Bottom };
    // What is seen of a layer (or folder) at the current frame, on the stage.
    QRectF contentBounds(const Document &doc, const Layer &layer);
    // Moves the layers to the side or middle of what they cover together; one
    // layer alone is placed on the canvas. False when nothing moved.
    bool align(Document &doc, const QVector<Uid> &layers, Align how);
    // Even spaces between three or more, the outermost staying where they are.
    bool distribute(Document &doc, const QVector<Uid> &layers, bool sideways);

    // --- The whole canvas ----------------------------------------------------
    enum class Turn { Right, Left, Half, MirrorAcross, MirrorDown };
    // Turns or mirrors everything on this page: drawings, masks, movements,
    // the camera and the paper itself.
    void turnCanvas(Document &doc, Turn turn);

    // Wipes what lies outside the selection from every visible drawing shown
    // now. Vector strokes go when they are wholly outside.
    int deleteOutsideSelection(Document &doc);

    // Each drawing of a layer onto a layer of its own, in a folder. Timing is
    // kept. Returns the folder.
    Uid drawingsToLayers(Document &doc, Uid layer);
    // The drawing layers of a folder back into one layer.
    Uid layersToDrawings(Document &doc, Uid folder);

} // namespace comic
} // namespace wp
