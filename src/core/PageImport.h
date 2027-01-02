#pragma once

#include "core/Types.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace wp {

class Document;
class Layer;
class PaletteList;
class Scene;

// Brings the pages of a drawing, a webtoon or slides into an animation, as
// layers that can be moved there. Nothing is drawn again: layers, lines and
// colours stay what they are.
namespace pageimport {

    enum class Arrange {
        InTurn, // Each page for a while, one after the other
        Strip, // All below each other, moving past like a page that is scrolled
        Scenes, // Each page is a timeline of its own
    };
    enum class Fit {
        Width, // As wide as the picture; taller pages go over its edge
        Whole, // All of the page is seen
        None, // Pixel for pixel
    };
    struct Options {
        Arrange arrange = Arrange::InTurn;
        Fit fit = Fit::Width;
        int hold = 48; // Frames for each page; one that moves stays until it is done
        bool travel = true; // InTurn: a page that is too tall moves up until its end is seen
        int at = 0; // The first frame
        QStringList pages; // Empty: all
    };
    struct Result {
        QVector<Uid> groups; // One for each page, in reading order
        Uid strip = 0; // What moves them all (Strip)
        int pages = 0;
        int end = 0; // The frame after the last one that was filled
        QString error;
        bool ok() const { return error.isEmpty(); }
    };

    // One undo step. `from` may be a copy of what `doc` shows.
    Result bring(Document &doc, const Scene &from, const Options &options);

    // Puts a layer (and its children) on the frames [from, to) of a timeline of
    // `total` frames: what it showed from its start, and nothing outside.
    void onFrames(Layer &layer, int from, int to, int total);

    // Adds the palettes and swatches that `into` does not have.
    void mergePalettes(PaletteList &into, const PaletteList &from);

} // namespace pageimport

} // namespace wp
